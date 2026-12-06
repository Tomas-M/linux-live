#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <math.h>

#include "feh.h"
#include "filelist.h"
#include "options.h"

#define VIEWER_MARGIN 20
#define ICON_PREFIX "slax-feh-"

typedef struct {
	GtkWidget *window, *toolbar, *frame, *canvas, *status, *zoom, *filename, *details;
	GtkScrolledWindow *scroll;
	GtkToolItem *delete_button, *crop_button;
	gib_list *current;
	GdkPixbuf *pixels;
	cairo_surface_t *surface;
	char *format;
	GdkRectangle selection;
	double anchor_x, anchor_y;
	gboolean dragging;
} Viewer;

typedef struct {
	double x, y, width, height, scale;
} ImageArea;

static const int zoom_percent[] = {0, 10, 25, 50, 75, 100, 125, 150, 200, 300, 400, 800};

/* Respect the viewport in Fit mode and preserve actual image pixels in the selection. */
static ImageArea image_area(Viewer *view)
{
	int width = gdk_pixbuf_get_width(view->pixels), height = gdk_pixbuf_get_height(view->pixels);
	int available_w = gtk_widget_get_allocated_width(view->canvas);
	int available_h = gtk_widget_get_allocated_height(view->canvas);
	int percent = zoom_percent[gtk_combo_box_get_active(GTK_COMBO_BOX(view->zoom))];
	double scale = percent ? percent / 100.0 : MIN(1, MIN((double)available_w / width, (double)available_h / height));
	ImageArea area = {.width = width * scale, .height = height * scale, .scale = scale};
	area.x = floor(MAX(0, (available_w - area.width) / 2));
	area.y = floor(MAX(0, (available_h - area.height) / 2));
	return area;
}

/* Give the scrolled window real image extents only at a fixed zoom. */
static void viewer_zoom(GtkComboBox *combo, Viewer *view)
{
	int percent = zoom_percent[gtk_combo_box_get_active(combo)];
	int width = percent ? (int)ceil(gdk_pixbuf_get_width(view->pixels) * (percent / 100.0)) : -1;
	int height = percent ? (int)ceil(gdk_pixbuf_get_height(view->pixels) * (percent / 100.0)) : -1;
	gtk_widget_set_size_request(view->canvas, width, height);
	gtk_widget_queue_draw(view->canvas);
}

/* Walk the same zoom levels from either the wheel or the dropdown. */
static gboolean viewer_scroll(GtkWidget *widget, GdkEventScroll *event, Viewer *view)
{
	(void)widget;
	double delta;
	if (event->direction == GDK_SCROLL_UP) delta = -1;
	else if (event->direction == GDK_SCROLL_DOWN) delta = 1;
	else if (event->direction == GDK_SCROLL_SMOOTH) delta = event->delta_y;
	else return FALSE;
	if (delta == 0) return FALSE;
	double percent = image_area(view).scale * 100;
	int next = -1;
	for (guint i = 1; i < G_N_ELEMENTS(zoom_percent); i++) {
		if (delta < 0 && zoom_percent[i] > percent + 0.01) { next = i; break; }
		if (delta > 0 && zoom_percent[i] < percent - 0.01) next = i;
	}
	if (next >= 0) gtk_combo_box_set_active(GTK_COMBO_BOX(view->zoom), next);
	return TRUE;
}

/* Paint the viewport and its frame white regardless of the GTK theme. */
static gboolean viewer_matte(GtkWidget *widget, cairo_t *cr, gpointer data)
{
	(void)data;
	cairo_save(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_rectangle(cr, 0, 0, gtk_widget_get_allocated_width(widget), gtk_widget_get_allocated_height(widget));
	cairo_fill(cr);
	cairo_restore(cr);
	return FALSE;
}

/* A selection must enclose pixels on both axes. */
static gboolean has_selection(Viewer *view)
{
	return view->selection.width > 0 && view->selection.height > 0;
}

/* Keep the Crop action in sync with the selected rectangle. */
static void set_selection(Viewer *view, GdkRectangle crop)
{
	view->selection = crop;
	gtk_widget_set_sensitive(GTK_WIDGET(view->crop_button), has_selection(view));
}

/* Paint the image over a white matte and dim only the pixels outside a selection. */
static gboolean viewer_draw(GtkWidget *widget, cairo_t *cr, Viewer *view)
{
	viewer_matte(widget, cr, NULL);
	if (!view->pixels) return FALSE;
	ImageArea area = image_area(view);
	cairo_save(cr);
	cairo_rectangle(cr, area.x, area.y, area.width, area.height);
	cairo_clip(cr);
	cairo_translate(cr, area.x, area.y);
	cairo_scale(cr, area.scale, area.scale);
	cairo_set_source_surface(cr, view->surface, 0, 0);
	cairo_paint(cr);
	if (has_selection(view)) {
		GdkRectangle crop = view->selection;
		cairo_rectangle(cr, 0, 0, gdk_pixbuf_get_width(view->pixels), gdk_pixbuf_get_height(view->pixels));
		cairo_rectangle(cr, crop.x, crop.y, crop.width, crop.height);
		cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
		cairo_set_source_rgba(cr, 0.35, 0.35, 0.35, 0.60);
		cairo_fill(cr);
		cairo_rectangle(cr, crop.x, crop.y, crop.width, crop.height);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_set_line_width(cr, 1 / area.scale);
		cairo_stroke(cr);
	}
	cairo_restore(cr);
	return FALSE;
}

/* A click clears the selection. Start dragging only on the image itself. */
static gboolean viewer_press(GtkWidget *widget, GdkEventButton *event, Viewer *view)
{
	if (event->button != GDK_BUTTON_PRIMARY || event->type != GDK_BUTTON_PRESS) return FALSE;
	ImageArea area = image_area(view);
	set_selection(view, (GdkRectangle){0});
	view->anchor_x = (event->x - area.x) / area.scale;
	view->anchor_y = (event->y - area.y) / area.scale;
	view->dragging = view->anchor_x >= 0 && view->anchor_x < gdk_pixbuf_get_width(view->pixels)
		&& view->anchor_y >= 0 && view->anchor_y < gdk_pixbuf_get_height(view->pixels);
	gtk_widget_grab_focus(widget);
	gtk_widget_queue_draw(widget);
	return TRUE;
}

/* Round outward to include touched pixels and clamp the drag to the source image. */
static void select_rectangle(Viewer *view, double x, double y)
{
	ImageArea area = image_area(view);
	x = CLAMP((x - area.x) / area.scale, 0, gdk_pixbuf_get_width(view->pixels));
	y = CLAMP((y - area.y) / area.scale, 0, gdk_pixbuf_get_height(view->pixels));
	int left = (int)floor(MIN(x, view->anchor_x)), top = (int)floor(MIN(y, view->anchor_y));
	set_selection(view, (GdkRectangle){left, top,
		x == view->anchor_x ? 0 : (int)ceil(MAX(x, view->anchor_x)) - left,
		y == view->anchor_y ? 0 : (int)ceil(MAX(y, view->anchor_y)) - top});
	gtk_widget_queue_draw(view->canvas);
}

/* Update the selected pixels while the pointer is grabbed by the canvas. */
static gboolean viewer_motion(GtkWidget *widget, GdkEventMotion *event, Viewer *view)
{
	(void)widget;
	if (!view->dragging) return FALSE;
	select_rectangle(view, event->x, event->y);
	return TRUE;
}

/* Include the final pointer position even when no motion event arrived there. */
static gboolean viewer_release(GtkWidget *widget, GdkEventButton *event, Viewer *view)
{
	(void)widget;
	if (event->button != GDK_BUTTON_PRIMARY || !view->dragging) return FALSE;
	select_rectangle(view, event->x, event->y);
	view->dragging = FALSE;
	return TRUE;
}

/* Keep the decoded image for edits and cache its Cairo surface across redraws. */
static void show_image(Viewer *view, GdkPixbuf *pixels)
{
	g_clear_object(&view->pixels);
	g_clear_pointer(&view->surface, cairo_surface_destroy);
	view->pixels = pixels;
	view->surface = gdk_cairo_surface_create_from_pixbuf(pixels, 1, NULL);
	feh_file *file = FEH_FILE(view->current->data);
	GStatBuf statbuf;
	guint64 size = g_stat(file->filename, &statbuf) == 0 ? (guint64)statbuf.st_size : MAX(0, file->size);
	g_autofree char *size_text = g_format_size(size);
	g_autofree char *details = g_strdup_printf("%d × %d px  ·  %s  ·  %s", gdk_pixbuf_get_width(pixels),
		gdk_pixbuf_get_height(pixels), size_text, view->format);
	g_autofree char *name = g_filename_display_name(file->name);
	gtk_label_set_text(GTK_LABEL(view->filename), name);
	gtk_widget_set_tooltip_text(view->filename, name);
	gtk_label_set_text(GTK_LABEL(view->details), details);
	gtk_window_set_title(GTK_WINDOW(view->window), name);
	gtk_widget_set_sensitive(GTK_WIDGET(view->delete_button), !path_is_url(file->filename));
	viewer_zoom(GTK_COMBO_BOX(view->zoom), view);
}

/* Use feh's loaders, then convert Imlib2's packed ARGB to GTK's pixel layout. */
static gboolean open_image(Viewer *view, gib_list *entry)
{
	feh_file *file = FEH_FILE(entry->data);
	Imlib_Image image = NULL;
	if (!feh_load_image(&image, file)) return FALSE;
	imlib_context_set_image(image);
	const DATA32 *argb = imlib_image_get_data_for_reading_only();
	if (!argb) { imlib_free_image(); return FALSE; }
	int width = imlib_image_get_width(), height = imlib_image_get_height();
	GdkPixbuf *pixels = gdk_pixbuf_new(GDK_COLORSPACE_RGB, imlib_image_has_alpha(), 8, width, height);
	if (!pixels) { imlib_free_image(); return FALSE; }
	int channels = gdk_pixbuf_get_n_channels(pixels);
	int stride = gdk_pixbuf_get_rowstride(pixels);
	for (int y = 0; y < height; y++) {
		guchar *rgb = gdk_pixbuf_get_pixels(pixels) + (gsize)y * stride;
		for (int x = 0; x < width; x++, rgb += channels, argb++) {
			rgb[0] = *argb >> 16;
			rgb[1] = *argb >> 8;
			rgb[2] = *argb;
			if (channels == 4) rgb[3] = *argb >> 24;
		}
	}
	const char *format = imlib_image_format();
	g_free(view->format);
	if (g_strcmp0(format, "jpeg") == 0) format = "jpg";
	view->format = g_ascii_strup(format ? format : "unknown", -1);
	imlib_free_image();
	view->current = entry;
	set_selection(view, (GdkRectangle){0});
	view->dragging = FALSE;
	show_image(view, pixels);
	return TRUE;
}

/* Preserve Slax's action order in dialogs that use a native header bar. */
static void dialog_action_order(GtkDialog *dialog)
{
	GtkWidget *header = gtk_dialog_get_header_bar(dialog);
	if (!GTK_IS_HEADER_BAR(header)) return;
	GtkWidget *accept = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_ACCEPT);
	GtkWidget *cancel = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_CANCEL);
	gtk_container_child_set(GTK_CONTAINER(header), accept, "pack-type", GTK_PACK_START, NULL);
	gtk_container_child_set(GTK_CONTAINER(header), cancel, "pack-type", GTK_PACK_END, NULL);
}

/* Show native messages with the safer response as the keyboard default. */
static gboolean viewer_message(Viewer *view, GtkMessageType type, const char *title, const char *detail, const char *action)
{
	g_autoptr(GtkWidget) dialog = g_object_ref_sink(gtk_message_dialog_new(GTK_WINDOW(view->window),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, type, GTK_BUTTONS_NONE, "%s", title));
	if (detail) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", detail);
	if (action) gtk_dialog_add_button(GTK_DIALOG(dialog), action, GTK_RESPONSE_ACCEPT);
	GtkWidget *cancel = gtk_dialog_add_button(GTK_DIALOG(dialog), action ? "_Cancel" : "_Close", GTK_RESPONSE_CANCEL);
	if (action) dialog_action_order(GTK_DIALOG(dialog));
	gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
	gtk_widget_grab_focus(cancel);
	int response = gtk_dialog_run(GTK_DIALOG(dialog));
	gtk_widget_destroy(dialog);
	return response == GTK_RESPONSE_ACCEPT;
}

/* Rotate the in-memory image and its selected rectangle together. */
static void viewer_rotate(GtkToolButton *button, Viewer *view)
{
	(void)button;
	GdkRectangle crop = view->selection;
	if (has_selection(view)) set_selection(view, (GdkRectangle){
		gdk_pixbuf_get_height(view->pixels) - crop.y - crop.height, crop.x, crop.height, crop.width});
	view->dragging = FALSE;
	show_image(view, gdk_pixbuf_rotate_simple(view->pixels, GDK_PIXBUF_ROTATE_CLOCKWISE));
}

/* Share the selected pixels with Copy and Crop. */
static GdkPixbuf *selection_pixels(Viewer *view)
{
	if (!has_selection(view)) return NULL;
	GdkRectangle crop = view->selection;
	return gdk_pixbuf_new_subpixbuf(view->pixels, crop.x, crop.y, crop.width, crop.height);
}

/* Pass PNG pixels to an X11 clipboard owner that outlives this window. */
static void viewer_copy(GtkToolButton *button, Viewer *view)
{
	(void)button;
	g_autoptr(GdkPixbuf) pixels = selection_pixels(view);
	if (!pixels) pixels = g_object_ref(view->pixels);
	g_autoptr(GError) error = NULL;
	char *buffer;
	gsize length;
	if (gdk_pixbuf_save_to_buffer(pixels, &buffer, &length, "png", &error, NULL)) {
		g_autoptr(GBytes) png = g_bytes_new_take(buffer, length);
		g_autoptr(GSubprocess) clip = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_SILENCE,
			&error, "xclip", "-selection", "clipboard", "-target", "image/png", "-in", NULL);
		if (clip && g_subprocess_communicate(clip, png, NULL, NULL, NULL, &error)
			&& g_subprocess_wait_check(clip, NULL, &error)) return;
	}
	viewer_message(view, GTK_MESSAGE_ERROR, "Could not copy the image", error->message, NULL);
}

/* Apply the crop to the displayed image so Save As can write the result. */
static void viewer_crop(GtkToolButton *button, Viewer *view)
{
	(void)button;
	g_autoptr(GdkPixbuf) selected = selection_pixels(view);
	if (!selected) return;
	GdkPixbuf *pixels = gdk_pixbuf_copy(selected);
	if (!pixels) {
		viewer_message(view, GTK_MESSAGE_ERROR, "Could not crop the image", NULL, NULL);
		return;
	}
	set_selection(view, (GdkRectangle){0});
	view->dragging = FALSE;
	show_image(view, pixels);
}

/* Use a writable GdkPixbuf format matching the chosen filename extension. */
static char *save_format(const char *filename)
{
	const char *dot = strrchr(filename, '.');
	if (!dot) return NULL;
	g_autoptr(GSList) formats = gdk_pixbuf_get_formats();
	for (GSList *link = formats; link; link = link->next) {
		GdkPixbufFormat *format = link->data;
		if (!gdk_pixbuf_format_is_writable(format)) continue;
		g_auto(GStrv) extensions = gdk_pixbuf_format_get_extensions(format);
		for (char **ext = extensions; *ext; ext++)
			if (g_ascii_strcasecmp(dot + 1, *ext) == 0) return gdk_pixbuf_format_get_name(format);
	}
	return NULL;
}

/* Encode before replacement so an encoding error leaves the destination intact. */
static void viewer_save(GtkToolButton *button, Viewer *view)
{
	(void)button;
	g_autoptr(GtkWidget) dialog = g_object_ref_sink(gtk_file_chooser_dialog_new("Save Image As", GTK_WINDOW(view->window),
		GTK_FILE_CHOOSER_ACTION_SAVE, "_Save", GTK_RESPONSE_ACCEPT, "_Cancel", GTK_RESPONSE_CANCEL, NULL));
	gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
	dialog_action_order(GTK_DIALOG(dialog));
	GtkFileChooser *chooser = GTK_FILE_CHOOSER(dialog);
	const char *source = FEH_FILE(view->current->data)->filename;
	g_autoptr(GFile) original = g_file_new_for_commandline_arg(source);
	g_autoptr(GFile) folder = g_file_get_parent(original);
	if (folder && g_file_is_native(folder)) gtk_file_chooser_set_current_folder_file(chooser, folder, NULL);
	g_autofree char *name = g_filename_display_basename(source);
	g_autofree char *original_format = save_format(name);
	if (!original_format) {
		char *dot = strrchr(name, '.');
		if (dot && dot != name) *dot = '\0';
		g_autofree char *png_name = g_strconcat(name, ".png", NULL);
		gtk_file_chooser_set_current_name(chooser, png_name);
	} else gtk_file_chooser_set_current_name(chooser, name);
	gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
	int response = gtk_dialog_run(GTK_DIALOG(dialog));
	g_autoptr(GFile) target = response == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_file(chooser) : NULL;
	gtk_widget_destroy(dialog);
	if (!target) return;
	g_autofree char *target_name = g_file_get_basename(target);
	g_autofree char *format = save_format(target_name);
	if (!format) {
		viewer_message(view, GTK_MESSAGE_ERROR, "Unsupported filename extension", "Choose a writable image format such as PNG or JPG.", NULL);
		return;
	}
	g_autoptr(GError) error = NULL;
	g_autoptr(GFileInfo) existing = g_file_query_info(target, G_FILE_ATTRIBUTE_ETAG_VALUE, G_FILE_QUERY_INFO_NONE, NULL, &error);
	if (!existing && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
		viewer_message(view, GTK_MESSAGE_ERROR, "Could not save the image", error->message, NULL);
		return;
	}
	g_clear_error(&error);
	if (existing) {
		g_autofree char *display_name = g_filename_display_name(target_name);
		g_autofree char *question = g_strdup_printf("Replace “%s”?", display_name);
		if (!viewer_message(view, GTK_MESSAGE_WARNING, question, "The existing file will be overwritten.", "_Replace")) return;
	}
	g_autofree char *buffer = NULL;
	gsize length;
	if (!gdk_pixbuf_save_to_buffer(view->pixels, &buffer, &length, format, &error, NULL)
		|| !g_file_replace_contents(target, buffer, length, existing ? g_file_info_get_etag(existing) : NULL,
			FALSE, G_FILE_CREATE_REPLACE_DESTINATION, NULL, NULL, &error))
		viewer_message(view, GTK_MESSAGE_ERROR, "Could not save the image", error->message, NULL);
}

/* Delete only the confirmed local file and continue at the next readable image. */
static void viewer_delete(GtkToolButton *button, Viewer *view)
{
	(void)button;
	feh_file *file = FEH_FILE(view->current->data);
	if (path_is_url(file->filename)) return;
	g_autofree char *name = g_filename_display_name(file->name);
	g_autofree char *question = g_strdup_printf("Delete “%s”?", name);
	if (!viewer_message(view, GTK_MESSAGE_WARNING, question, "This permanently deletes the file.", "_Delete")) return;
	g_autoptr(GFile) target = g_file_new_for_path(file->filename);
	g_autoptr(GError) error = NULL;
	if (!g_file_delete(target, NULL, &error)) {
		viewer_message(view, GTK_MESSAGE_ERROR, "Could not delete the file", error->message, NULL);
		return;
	}
	gib_list *next = view->current->next;
	filelist = feh_file_remove_from_list(filelist, view->current);
	for (gib_list *entry = next; entry; entry = entry->next)
		if (open_image(view, entry)) return;
	for (gib_list *entry = filelist; entry && entry != next; entry = entry->next)
		if (open_image(view, entry)) return;
	gtk_widget_destroy(view->window);
}

/* Give the image the entire window when the window manager enters fullscreen. */
static gboolean viewer_window_state(GtkWidget *widget, GdkEventWindowState *event, Viewer *view)
{
	(void)widget;
	if (!(event->changed_mask & GDK_WINDOW_STATE_FULLSCREEN)) return FALSE;
	gboolean full = (event->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) != 0;
	gtk_widget_set_visible(view->toolbar, !full);
	gtk_widget_set_visible(view->status, !full);
	gtk_container_set_border_width(GTK_CONTAINER(view->frame), full ? 0 : VIEWER_MARGIN);
	GtkPolicyType policy = full ? GTK_POLICY_EXTERNAL : GTK_POLICY_AUTOMATIC;
	gtk_scrolled_window_set_policy(view->scroll, policy, policy);
	if (full) gtk_widget_grab_focus(view->canvas);
	return FALSE;
}

/* The toolbar and F11 use the same fullscreen transition. */
static void viewer_fullscreen(GtkToolButton *button, Viewer *view)
{
	(void)button;
	if (gdk_window_get_state(gtk_widget_get_window(view->window)) & GDK_WINDOW_STATE_FULLSCREEN)
		gtk_window_unfullscreen(GTK_WINDOW(view->window));
	else gtk_window_fullscreen(GTK_WINDOW(view->window));
}

/* Retain keyboard navigation between the images supplied to feh. */
static gboolean viewer_key(GtkWidget *widget, GdkEventKey *event, Viewer *view)
{
	if (event->keyval == GDK_KEY_F11) viewer_fullscreen(NULL, view);
	else if (event->keyval == GDK_KEY_Escape) {
		if (gdk_window_get_state(gtk_widget_get_window(widget)) & GDK_WINDOW_STATE_FULLSCREEN)
			gtk_window_unfullscreen(GTK_WINDOW(widget));
		else gtk_widget_destroy(widget);
	} else if (event->keyval == GDK_KEY_c && (event->state & GDK_CONTROL_MASK)) viewer_copy(NULL, view);
	else if (gtk_widget_has_focus(view->canvas) && (event->keyval == GDK_KEY_Left || event->keyval == GDK_KEY_Right)) {
		gboolean forward = event->keyval == GDK_KEY_Right;
		gib_list *entry = view->current;
		for (int i = 1; i < filelist_len; i++) {
			entry = forward ? entry->next : entry->prev;
			if (!entry) entry = forward ? filelist : gib_list_last(filelist);
			if (open_image(view, entry)) break;
		}
	} else return FALSE;
	return TRUE;
}

/* Create a named, keyboard-focusable action with a theme-colored SVG. */
static GtkToolItem *tool_button(GtkToolbar *toolbar, const char *icon, const char *label, GCallback click, Viewer *view)
{
	GtkToolItem *item = gtk_tool_button_new(NULL, label);
	gtk_tool_button_set_icon_name(GTK_TOOL_BUTTON(item), icon);
	gtk_widget_set_tooltip_text(GTK_WIDGET(item), label);
	g_signal_connect(item, "clicked", click, view);
	gtk_toolbar_insert(toolbar, item, -1);
	return item;
}

/* Leave the GTK loop cleanly when the viewer is closed or interrupted. */
static gboolean stop_viewer(gpointer window)
{
	gtk_widget_destroy(window);
	return G_SOURCE_CONTINUE;
}

/* The normal file and screenshot entry points share this GTK window. */
int slax_viewer_run(void)
{
	if (!gtk_init_check(NULL, NULL)) {
		weprintf("could not open the image viewer display");
		return 1;
	}
	gdk_set_program_class("feh");
	gtk_icon_theme_add_resource_path(gtk_icon_theme_get_default(), "/org/slax/feh/icons");
	Viewer view = {0};
	view.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_icon_name(GTK_WINDOW(view.window), "feh");
	GdkDisplay *display = gtk_widget_get_display(view.window);
	GdkRectangle workarea;
	GdkMonitor *monitor = gdk_display_get_primary_monitor(display);
	if (!monitor) monitor = gdk_display_get_monitor(display, 0);
	gdk_monitor_get_workarea(monitor, &workarea);
	gtk_window_set_default_size(GTK_WINDOW(view.window), opt.geom_w ? (int)opt.geom_w : workarea.width * 2 / 3,
		opt.geom_h ? (int)opt.geom_h : workarea.height * 2 / 3);
	GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add(GTK_CONTAINER(view.window), body);
	view.toolbar = gtk_toolbar_new();
	GtkToolbar *toolbar = GTK_TOOLBAR(view.toolbar);
	gtk_toolbar_set_style(toolbar, GTK_TOOLBAR_ICONS);
	gtk_toolbar_set_icon_size(toolbar, GTK_ICON_SIZE_SMALL_TOOLBAR);
	gtk_box_pack_start(GTK_BOX(body), view.toolbar, FALSE, FALSE, 0);
	tool_button(toolbar, ICON_PREFIX "rotate-right-symbolic", "Rotate Clockwise", G_CALLBACK(viewer_rotate), &view);
	view.delete_button = tool_button(toolbar, ICON_PREFIX "trash-can-symbolic", "Delete", G_CALLBACK(viewer_delete), &view);
	tool_button(toolbar, ICON_PREFIX "copy-symbolic", "Copy (Ctrl+C)", G_CALLBACK(viewer_copy), &view);
	view.crop_button = tool_button(toolbar, ICON_PREFIX "crop-simple-symbolic", "Crop", G_CALLBACK(viewer_crop), &view);
	tool_button(toolbar, ICON_PREFIX "floppy-disk-symbolic", "Save As…", G_CALLBACK(viewer_save), &view);
	GtkToolItem *spacer = gtk_separator_tool_item_new();
	gtk_separator_tool_item_set_draw(GTK_SEPARATOR_TOOL_ITEM(spacer), FALSE);
	gtk_tool_item_set_expand(spacer, TRUE);
	gtk_toolbar_insert(toolbar, spacer, -1);
	view.zoom = gtk_combo_box_text_new();
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(view.zoom), "Fit");
	for (guint i = 1; i < G_N_ELEMENTS(zoom_percent); i++) {
		g_autofree char *label = g_strdup_printf("%d%%", zoom_percent[i]);
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(view.zoom), label);
	}
	gtk_combo_box_set_active(GTK_COMBO_BOX(view.zoom), 0);
	gtk_widget_set_tooltip_text(view.zoom, "Zoom");
	atk_object_set_name(gtk_widget_get_accessible(view.zoom), "Zoom");
	GtkToolItem *zoom_item = gtk_tool_item_new();
	gtk_container_add(GTK_CONTAINER(zoom_item), view.zoom);
	gtk_toolbar_insert(toolbar, zoom_item, -1);
	tool_button(toolbar, ICON_PREFIX "expand-symbolic", "Fullscreen (F11)", G_CALLBACK(viewer_fullscreen), &view);

	GtkWidget *background = gtk_event_box_new();
	gtk_widget_set_app_paintable(background, TRUE);
	g_signal_connect(background, "draw", G_CALLBACK(viewer_matte), NULL);
	view.frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add(GTK_CONTAINER(background), view.frame);
	gtk_container_set_border_width(GTK_CONTAINER(view.frame), VIEWER_MARGIN);
	gtk_box_pack_start(GTK_BOX(body), background, TRUE, TRUE, 0);
	view.scroll = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new(NULL, NULL));
	gtk_scrolled_window_set_policy(view.scroll, GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_box_pack_start(GTK_BOX(view.frame), GTK_WIDGET(view.scroll), TRUE, TRUE, 0);
	view.canvas = gtk_drawing_area_new();
	gtk_widget_set_can_focus(view.canvas, TRUE);
	gtk_widget_add_events(view.canvas, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK
		| GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
	gtk_container_add(GTK_CONTAINER(view.scroll), view.canvas);

	view.status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_container_set_border_width(GTK_CONTAINER(view.status), 8);
	view.filename = gtk_label_new(NULL);
	gtk_label_set_ellipsize(GTK_LABEL(view.filename), PANGO_ELLIPSIZE_MIDDLE);
	gtk_label_set_xalign(GTK_LABEL(view.filename), 0);
	view.details = gtk_label_new(NULL);
	gtk_box_pack_start(GTK_BOX(view.status), view.filename, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(view.status), view.details, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(body), view.status, FALSE, FALSE, 0);

	g_signal_connect(view.canvas, "draw", G_CALLBACK(viewer_draw), &view);
	g_signal_connect(view.canvas, "button-press-event", G_CALLBACK(viewer_press), &view);
	g_signal_connect(view.canvas, "motion-notify-event", G_CALLBACK(viewer_motion), &view);
	g_signal_connect(view.canvas, "button-release-event", G_CALLBACK(viewer_release), &view);
	g_signal_connect(view.canvas, "scroll-event", G_CALLBACK(viewer_scroll), &view);
	g_signal_connect(view.zoom, "changed", G_CALLBACK(viewer_zoom), &view);
	g_signal_connect(view.window, "key-press-event", G_CALLBACK(viewer_key), &view);
	g_signal_connect(view.window, "window-state-event", G_CALLBACK(viewer_window_state), &view);
	for (gib_list *entry = filelist; entry; entry = entry->next)
		if (open_image(&view, entry)) break;
	if (!view.pixels) {
		viewer_message(&view, GTK_MESSAGE_ERROR, "Could not open an image", NULL, NULL);
		gtk_widget_destroy(view.window);
		return 1;
	}
	g_signal_connect(view.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
	gtk_widget_show_all(view.window);
	gtk_widget_grab_focus(view.canvas);
	if (opt.full_screen) gtk_window_fullscreen(GTK_WINDOW(view.window));
	guint terminate = g_unix_signal_add(SIGTERM, stop_viewer, view.window);
	guint interrupt = g_unix_signal_add(SIGINT, stop_viewer, view.window);
	gtk_main();
	g_source_remove(terminate);
	g_source_remove(interrupt);
	g_object_unref(view.pixels);
	cairo_surface_destroy(view.surface);
	g_free(view.format);
	return 0;
}
