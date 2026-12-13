#include "installer.h"
#include "images.h"
#include <gtk/gtk.h>
#include <libudev.h>
#include <dirent.h>
#include <mntent.h>
#include <set>
#include <cstring>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>

static GtkWidget *window;
static GdkPixbuf *images[7];

struct GtkUi
{
   GtkWidget *rail,*steps[PageCount],*numbers[PageCount],*step,*heading,*intro,*stack,*path,*browse,*message,*messageBox,*sourceCheck;
   GtkWidget *devices,*deviceScroll,*empty,*erase,*target[2],*status,*percent,*progress,*result;
   GtkWidget *back,*eject,*next,*footerLabel,*footerStatus,*content;
   GdkCursor *progressCursor=nullptr;
   bool updating=false;
} ui;

// Use GTK's native text layout, font fallback and accessible labels.
static GtkWidget *label(const char *text,int size=14,bool bold=false)
{
   auto widget=gtk_label_new(text);
   gtk_label_set_xalign(GTK_LABEL(widget),0);
   auto attributes=pango_attr_list_new();
   pango_attr_list_insert(attributes,pango_attr_size_new_absolute(size*PANGO_SCALE));
   if (bold) pango_attr_list_insert(attributes,pango_attr_weight_new(PANGO_WEIGHT_SEMIBOLD));
   gtk_label_set_attributes(GTK_LABEL(widget),attributes);
   pango_attr_list_unref(attributes);
   return widget;
}

// Native wrapping keeps long paths, Unicode names and errors usable in narrow windows.
static void wrap(GtkWidget *widget)
{
   gtk_label_set_line_wrap(GTK_LABEL(widget),true);
   gtk_label_set_line_wrap_mode(GTK_LABEL(widget),PANGO_WRAP_WORD_CHAR);
}

// Compact labels keep a single row even when the system font is wider.
static void singleLine(GtkWidget *widget,PangoEllipsizeMode ellipsize=PANGO_ELLIPSIZE_END)
{
   gtk_label_set_single_line_mode(GTK_LABEL(widget),true);
   gtk_label_set_ellipsize(GTK_LABEL(widget),ellipsize);
}

// Tint Partition Manager's icon mask with the current GTK foreground, including dark themes.
static gboolean drawIcon(GtkWidget *widget,cairo_t *cr,gpointer)
{
   auto context=gtk_widget_get_style_context(widget);
   int width=gtk_widget_get_allocated_width(widget),height=gtk_widget_get_allocated_height(widget);
   gtk_render_background(context,cr,0,0,width,height);
   auto pixbuf=static_cast<GdkPixbuf *>(g_object_get_data(G_OBJECT(widget),"icon"));
   cairo_push_group(cr); gdk_cairo_set_source_pixbuf(cr,pixbuf,(width-gdk_pixbuf_get_width(pixbuf))/2.0,(height-gdk_pixbuf_get_height(pixbuf))/2.0); cairo_paint(cr);
   auto mask=cairo_pop_group(cr); GdkRGBA color;
   gtk_style_context_get_color(context,gtk_widget_get_state_flags(widget),&color);
   gdk_cairo_set_source_rgba(cr,&color); cairo_mask(cr,mask); cairo_pattern_destroy(mask);
   return FALSE;
}

// Share the bundled status symbols between the final page and native error dialogs.
static void setStatusIcon(GtkWidget *widget,bool failed,int size=32)
{
   int icon=failed?6:5;
   if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget),"icon-id"))==icon) return;
   g_object_set_data(G_OBJECT(widget),"icon-id",GINT_TO_POINTER(icon));
   g_object_set_data_full(G_OBJECT(widget),"icon",gdk_pixbuf_scale_simple(images[icon],size,size,GDK_INTERP_BILINEAR),g_object_unref);
   auto context=gtk_widget_get_style_context(widget);
   gtk_style_context_remove_class(context,"installer-success"); gtk_style_context_remove_class(context,"installer-failure");
   gtk_style_context_add_class(context,failed?"installer-failure":"installer-success"); gtk_widget_queue_draw(widget);
}

// Refresh native rows only when discovery changes, preserving focus between scans.
static void updateWindow()
{
   ui.updating=true;
   int page=app.page;
   gtk_window_set_deletable(GTK_WINDOW(window),!app.locked());
   gtk_label_set_text(GTK_LABEL(ui.step),app.stepText().c_str());
   gtk_label_set_text(GTK_LABEL(ui.heading),app.heading().c_str());
   gtk_label_set_text(GTK_LABEL(ui.intro),app.introduction().c_str());
   for (int i=0; i<PageCount; i++)
   {
      auto context=gtk_widget_get_style_context(ui.numbers[i]);
      gtk_style_context_remove_class(context,"current"); gtk_style_context_remove_class(context,"done");
      if (i==page) gtk_style_context_add_class(context,"current");
      if (i<page) gtk_style_context_add_class(context,"done");
      gtk_widget_set_sensitive(ui.steps[i],i<=page);
   }
   gtk_stack_set_visible_child_name(GTK_STACK(ui.stack),std::to_string(page).c_str());
   gtk_box_set_child_packing(GTK_BOX(ui.content),ui.stack,page==TargetPage,page==TargetPage,0,GTK_PACK_START);
   gtk_widget_set_margin_bottom(ui.content,page==TargetPage?12:29);
   if (app.iso.path!=gtk_entry_get_text(GTK_ENTRY(ui.path))) gtk_entry_set_text(GTK_ENTRY(ui.path),app.iso.path.c_str());
   gtk_label_set_text(GTK_LABEL(ui.message),app.message().c_str());
   gtk_widget_set_visible(ui.sourceCheck,!app.message().empty());
   gtk_widget_set_visible(ui.messageBox,page==SourcePage);
   gtk_label_set_text(GTK_LABEL(ui.footerStatus),(page>=SourcePage && page<InstallationPage && app.pending!=None?app.progressText():"").c_str());
   auto currentRows=gtk_container_get_children(GTK_CONTAINER(ui.devices));
   bool changed=g_list_length(currentRows)!=app.devices.size();
   for (size_t i=0; !changed && i<app.devices.size(); i++)
   {
      auto row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(ui.devices),i);
      auto radio=G_OBJECT(g_object_get_data(G_OBJECT(row),"radio"));
      changed=app.devices[i].id!=static_cast<const char *>(g_object_get_data(radio,"device-id"));
   }
   g_list_free(currentRows);
   if (changed)
   {
      auto children=gtk_container_get_children(GTK_CONTAINER(ui.devices));
      for (auto item=children; item; item=item->next) gtk_widget_destroy(GTK_WIDGET(item->data));
      g_list_free(children);
      for (const auto &device:app.devices)
      {
         auto row=gtk_list_box_row_new(),box=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
         gtk_widget_set_margin_start(box,11); gtk_widget_set_margin_end(box,11);
         gtk_widget_set_margin_top(box,9); gtk_widget_set_margin_bottom(box,9);
         auto badge=gtk_drawing_area_new(); gtk_widget_set_size_request(badge,42,42); gtk_widget_set_valign(badge,GTK_ALIGN_CENTER);
         g_signal_connect(badge,"draw",G_CALLBACK(drawIcon),nullptr);
         gtk_style_context_add_class(gtk_widget_get_style_context(badge),"drive-badge");
         auto text=gtk_box_new(GTK_ORIENTATION_VERTICAL,1); gtk_widget_set_valign(text,GTK_ALIGN_CENTER);
         auto name=label(device.name.c_str(),13,true),detail=label("",13);
         gtk_label_set_ellipsize(GTK_LABEL(name),PANGO_ELLIPSIZE_END);
         gtk_label_set_ellipsize(GTK_LABEL(detail),PANGO_ELLIPSIZE_END);
         gtk_box_pack_start(GTK_BOX(text),name,false,false,0); gtk_box_pack_start(GTK_BOX(text),detail,false,false,0);
         auto none=gtk_radio_button_new(nullptr); g_object_ref_sink(none);
         auto radio=gtk_radio_button_new_from_widget(GTK_RADIO_BUTTON(none)); gtk_widget_set_valign(radio,GTK_ALIGN_CENTER);
         g_object_set_data_full(G_OBJECT(radio),"none",none,g_object_unref);
         g_object_set_data_full(G_OBJECT(radio),"device-id",g_strdup(device.id.c_str()),g_free);
         g_object_set_data(G_OBJECT(row),"radio",radio); g_object_set_data(G_OBJECT(row),"detail",detail); g_object_set_data(G_OBJECT(row),"name",name); g_object_set_data(G_OBJECT(row),"badge",badge);
         g_signal_connect(radio,"clicked",G_CALLBACK(+[](GtkButton *button,gpointer)
         {
            if (!ui.updating) app.activate(Select,static_cast<const char *>(g_object_get_data(G_OBJECT(button),"device-id")));
         }),nullptr);
         gtk_box_pack_start(GTK_BOX(box),badge,false,false,0); gtk_box_pack_start(GTK_BOX(box),text,true,true,0); gtk_box_pack_end(GTK_BOX(box),radio,false,false,0);
         gtk_container_add(GTK_CONTAINER(row),box); gtk_container_add(GTK_CONTAINER(ui.devices),row);
      }
      gtk_widget_show_all(ui.devices);
   }
   for (size_t i=0; i<app.devices.size(); i++)
   {
      const auto &device=app.devices[i];
      auto row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(ui.devices),i);
      gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(row),"name")),device.name.c_str());
      auto badge=GTK_WIDGET(g_object_get_data(G_OBJECT(row),"badge"));
      int icon=deviceIcon(device)+2;
      if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(badge),"icon-id"))!=icon)
      {
         g_object_set_data(G_OBJECT(badge),"icon-id",GINT_TO_POINTER(icon));
         g_object_set_data_full(G_OBJECT(badge),"icon",gdk_pixbuf_scale_simple(images[icon],24,24,GDK_INTERP_BILINEAR),g_object_unref);
         gtk_widget_queue_draw(badge);
      }
      auto radio=GTK_TOGGLE_BUTTON(g_object_get_data(G_OBJECT(row),"radio"));
      bool selected=app.isSelected(device);
      gtk_toggle_button_set_active(radio,selected);
      if (!selected) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_object_get_data(G_OBJECT(radio),"none")),true);
      auto rowStyle=gtk_widget_get_style_context(GTK_WIDGET(row));
      gtk_style_context_remove_class(rowStyle,"selected");
      if (selected) gtk_style_context_add_class(rowStyle,"selected");
      auto detail=GTK_LABEL(g_object_get_data(G_OBJECT(row),"detail"));
      auto location=g_markup_escape_text(deviceLocation(device).c_str(),-1);
      auto metadata=g_markup_escape_text((sizeText(device.bytes)+" · "+device.detail).c_str(),-1);
      gtk_label_set_markup(detail,("<b>"+std::string(location)+"</b> · "+metadata).c_str());
      g_free(location); g_free(metadata);
      gtk_widget_set_tooltip_text(GTK_WIDGET(row),(device.path+"\n"+device.name+"\n"+sizeText(device.bytes)).c_str());
   }
   gtk_widget_set_sensitive(ui.devices,app.pending==None);
   gtk_widget_set_visible(ui.empty,app.devices.empty());
   gtk_widget_set_visible(ui.deviceScroll,!app.devices.empty());
   gtk_widget_set_visible(ui.erase,!app.devices.empty());
   gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui.erase),app.erase);
   gtk_widget_set_sensitive(ui.erase,!app.devices.empty() && app.pending==None);
   for (auto target:ui.target) gtk_label_set_text(GTK_LABEL(target),app.target.c_str());
   gtk_label_set_text(GTK_LABEL(ui.status),app.progressText().c_str());
   gtk_label_set_text(GTK_LABEL(ui.percent),(std::to_string(app.percent)+"%").c_str());
   gtk_widget_set_visible(ui.percent,!app.indeterminate());
   if (!app.indeterminate()) gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui.progress),app.percent/100.0);
   setStatusIcon(ui.result,!app.error.empty());
   gtk_widget_set_sensitive(ui.back,page!=WelcomePage && !app.locked());
   gtk_widget_set_visible(ui.eject,page==FinishPage); gtk_widget_set_sensitive(ui.eject,app.canEject());
   gtk_widget_set_sensitive(ui.browse,app.pending==None || app.pending==CheckSource);
   gtk_widget_set_sensitive(ui.path,app.pending==None || app.pending==CheckSource);
   gtk_widget_set_sensitive(ui.next,app.canContinue());
   auto next=app.nextLabel();
   if (strcmp(gtk_button_get_label(GTK_BUTTON(ui.next)),next)) gtk_button_set_label(GTK_BUTTON(ui.next),next);
   gdk_window_set_cursor(gtk_widget_get_window(window),app.busy()?ui.progressCursor:nullptr);
   ui.updating=false;
}

// All callers run on GTK's owning thread; GTK performs ordinary widget invalidation.
void invalidate()
{
   if (window) updateWindow();
}

// Native closing follows the same path as the window-manager close button.
void windowAction(Action action)
{
   if (action==Close) { ui.updating=true; gtk_widget_destroy(window); }
}

// Keep Browse native, modal and independent of shell quoting.
std::string chooseImage(bool directory)
{
   auto title=directory?tr("Choose a Slax source directory"):tr("Choose a source Slax ISO image");
   auto dialog=gtk_file_chooser_native_new(title,GTK_WINDOW(window),directory?GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER:GTK_FILE_CHOOSER_ACTION_OPEN,directory?tr("Select"):tr("Open"),tr("Cancel"));
   gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog),true);
   if (!directory)
   {
      auto filter=gtk_file_filter_new(); gtk_file_filter_set_name(filter,tr("ISO images (*.iso)"));
      // Native chooser backends support glob filters; enumerate the ASCII extension's case variants.
      for (char i:{'i','I'}) for (char s:{'s','S'}) for (char o:{'o','O'})
         gtk_file_filter_add_pattern(filter,("*."+std::string({i,s,o})).c_str());
      gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog),filter);
   }
   if (!app.iso.path.empty()) gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(dialog),app.iso.path.c_str());
   std::string path;
   if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog))==GTK_RESPONSE_ACCEPT)
   {
      char *filename=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog)); path=filename; g_free(filename);
   }
   g_object_unref(dialog);
   return path;
}

// Confirm with a normal GTK dialog and default to Cancel.
bool confirmInstall(const std::string &target,bool erase)
{
   auto title=erase?tr("Erase disk and install Slax?"):tr("Install Slax?");
   auto dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(window),GTK_DIALOG_MODAL,tr("Install"),GTK_RESPONSE_ACCEPT,tr("Cancel"),GTK_RESPONSE_CANCEL,nullptr);
   gtk_dialog_set_alternative_button_order(GTK_DIALOG(dialog),GTK_RESPONSE_ACCEPT,GTK_RESPONSE_CANCEL,-1);
   gtk_window_set_default_size(GTK_WINDOW(dialog),640,430);
   auto content=gtk_dialog_get_content_area(GTK_DIALOG(dialog)); gtk_container_set_border_width(GTK_CONTAINER(content),14);
   gtk_box_set_spacing(GTK_BOX(content),12);
   auto scroll=gtk_scrolled_window_new(nullptr,nullptr); gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
   gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll),GTK_SHADOW_IN);
   auto text=gtk_text_view_new(); gtk_text_view_set_editable(GTK_TEXT_VIEW(text),false); gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(text),false);
   gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text),GTK_WRAP_WORD_CHAR);
   gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text),12); gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text),12);
   gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text),12); gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text),12);
   gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),target.c_str(),-1);
   gtk_container_add(GTK_CONTAINER(scroll),text); gtk_box_pack_start(GTK_BOX(content),scroll,true,true,0);
   gtk_widget_show_all(dialog);
   gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);
   gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL));
   bool accepted=gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT;
   gtk_widget_destroy(dialog);
   return accepted;
}

// Source and target errors use native modal dialogs and ordinary text colors.
void showInstallError(const std::string &message)
{
   auto dialog=gtk_message_dialog_new(GTK_WINDOW(window),GTK_DIALOG_MODAL,GTK_MESSAGE_OTHER,GTK_BUTTONS_OK,"%s",message.c_str());
   auto icon=gtk_drawing_area_new(); gtk_widget_set_size_request(icon,42,42); setStatusIcon(icon,true);
   g_signal_connect(icon,"draw",G_CALLBACK(drawIcon),nullptr);
   gtk_message_dialog_set_image(GTK_MESSAGE_DIALOG(dialog),icon); gtk_widget_show(icon);
   gtk_window_set_title(GTK_WINDOW(dialog),app.errorTitle());
   auto actions=gtk_dialog_get_action_area(GTK_DIALOG(dialog));
   gtk_button_box_set_layout(GTK_BUTTON_BOX(actions),GTK_BUTTONBOX_END);
   gtk_container_set_border_width(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),14);
   gtk_dialog_run(GTK_DIALOG(dialog)); gtk_widget_destroy(dialog);
}

// Build the reference layout from native GTK widgets in an ordinary decorated window.
int runWindow()
{
   if (!gtk_init_check(nullptr,nullptr)) { fprintf(stderr,"Open the installer in a Slax graphical session.\n"); return 1; }
   for (auto locale=g_get_language_names(); *locale; ++locale) if (useInstallerLocale(*locale)) break;
   ui.progressCursor=gdk_cursor_new_from_name(gdk_display_get_default(),"progress");
   for (int i=0; i<7; i++)
   {
      auto loader=gdk_pixbuf_loader_new();
      gdk_pixbuf_loader_write(loader,installer_images[i].data,installer_images[i].size,nullptr);
      gdk_pixbuf_loader_close(loader,nullptr); images[i]=GDK_PIXBUF(g_object_ref(gdk_pixbuf_loader_get_pixbuf(loader))); g_object_unref(loader);
   }
   gboolean dark=false; gchar *theme=nullptr;
   g_object_get(gtk_settings_get_default(),"gtk-application-prefer-dark-theme",&dark,"gtk-theme-name",&theme,nullptr);
   dark=dark || (theme && (strstr(theme,"dark") || strstr(theme,"Dark"))); g_free(theme);
   std::string css=".slax-installer {font-size:14px;} #installer-content {font-size:13px;} #installer-rail {background:"+std::string(dark?"#263125":"#ecf3e7")+";} .step-number {border-radius:0;} .step-number.current {background:"+(dark?"#a8de89":"#397721")+";color:"+(dark?"#182810":"white")+";} .step-number.done,.drive-badge {color:"+(dark?"#a8de89":"#397721")+";} #installer-next {font-weight:normal;}";
   css+="#installer-devices {background:transparent;} #installer-devices row {padding:0; margin-bottom:8px; border:1px solid "+std::string(dark?"#434b42":"#d9e0d8")+"; border-radius:7px;} #installer-devices row:last-child {margin-bottom:0;} #installer-devices row.selected {background:"+(dark?"#293d25":"#eef7e7")+"; border-color:"+(dark?"#a8de89":"#397721")+";} .drive-badge {background:"+(dark?"#263125":"#ecf3e7")+"; border-radius:6px;} .installer-message {color:"+(dark?"#b4bfb2":"#546056")+";}";
   css+=".drive-badge {padding:0;}";
   css+=".installer-success {color:"+std::string(dark?"#a8de89":"#397721")+";} .installer-failure {color:"+(dark?"#ffafaf":"#a33c36")+";}";
   auto provider=gtk_css_provider_new(); gtk_css_provider_load_from_data(provider,css.c_str(),-1,nullptr);
   gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),GTK_STYLE_PROVIDER(provider),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION); g_object_unref(provider);
   window=gtk_window_new(GTK_WINDOW_TOPLEVEL);
   gtk_window_set_title(GTK_WINDOW(window),tr("Slax Installer")); gtk_window_set_icon(GTK_WINDOW(window),images[0]);
   gtk_style_context_add_class(gtk_widget_get_style_context(window),"slax-installer");
   gtk_window_set_wmclass(GTK_WINDOW(window),"slax-usb-installer","SlaxUsbInstaller");
   auto monitor=gdk_display_get_primary_monitor(gdk_display_get_default());
   if (!monitor) monitor=gdk_display_get_monitor(gdk_display_get_default(),0);
   GdkRectangle workarea; gdk_monitor_get_workarea(monitor,&workarea);
   gtk_window_set_default_size(GTK_WINDOW(window),std::min(832,workarea.width-32),std::min(540,workarea.height-70));
   gtk_window_set_position(GTK_WINDOW(window),GTK_WIN_POS_CENTER);
   GdkGeometry geometry={}; geometry.min_width=720; geometry.min_height=400;
   gtk_window_set_geometry_hints(GTK_WINDOW(window),nullptr,&geometry,GDK_HINT_MIN_SIZE);
   auto root=gtk_box_new(GTK_ORIENTATION_VERTICAL,0),body=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
   gtk_container_add(GTK_CONTAINER(window),root); gtk_box_pack_start(GTK_BOX(root),body,true,true,0);
   ui.rail=gtk_box_new(GTK_ORIENTATION_VERTICAL,0); gtk_widget_set_name(ui.rail,"installer-rail");
   gtk_box_pack_start(GTK_BOX(body),ui.rail,false,false,0);
   auto brand=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,9);
   gtk_widget_set_margin_top(brand,28); gtk_widget_set_margin_start(brand,25); gtk_widget_set_margin_bottom(brand,22);
   for (int i=0; i<2; i++)
   {
      int width=i?83:32,height=i?30:32;
      auto pixbuf=gdk_pixbuf_scale_simple(images[i],width,height,GDK_INTERP_BILINEAR);
      gtk_box_pack_start(GTK_BOX(brand),gtk_image_new_from_pixbuf(pixbuf),false,false,0); g_object_unref(pixbuf);
   }
   gtk_box_pack_start(GTK_BOX(ui.rail),brand,false,false,0);

   auto steps=wizardSteps();
   for (int i=0; i<PageCount; i++)
   {
      auto row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10); gtk_widget_set_size_request(row,-1,31); gtk_widget_set_margin_bottom(row,9); gtk_widget_set_margin_start(row,22); gtk_widget_set_margin_end(row,10);
      ui.numbers[i]=label(std::to_string(i+1).c_str(),13); gtk_label_set_xalign(GTK_LABEL(ui.numbers[i]),0.5);
      gtk_widget_set_size_request(ui.numbers[i],24,24); gtk_widget_set_valign(ui.numbers[i],GTK_ALIGN_CENTER); gtk_style_context_add_class(gtk_widget_get_style_context(ui.numbers[i]),"step-number");
      ui.steps[i]=label(steps[i]); singleLine(ui.steps[i]);
      gtk_box_pack_start(GTK_BOX(row),ui.numbers[i],false,false,0); gtk_box_pack_start(GTK_BOX(row),ui.steps[i],true,true,0);
      gtk_box_pack_start(GTK_BOX(ui.rail),row,false,false,0);
   }
   auto scroller=gtk_scrolled_window_new(nullptr,nullptr); gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
   gtk_box_pack_start(GTK_BOX(body),scroller,true,true,0);
   auto main=gtk_box_new(GTK_ORIENTATION_VERTICAL,0); ui.content=main; gtk_widget_set_name(main,"installer-content");
   gtk_widget_set_margin_top(main,29); gtk_widget_set_margin_bottom(main,29); gtk_widget_set_margin_start(main,30); gtk_widget_set_margin_end(main,30);
   gtk_container_add(GTK_CONTAINER(scroller),main);
   ui.step=label("",13); singleLine(ui.step);
   ui.heading=label("",28); ui.intro=label("",14); wrap(ui.heading); wrap(ui.intro);
   gtk_box_pack_start(GTK_BOX(main),ui.step,false,false,0); gtk_widget_set_margin_bottom(ui.step,12);
   gtk_box_pack_start(GTK_BOX(main),ui.heading,false,false,0); gtk_widget_set_margin_bottom(ui.heading,9);
   gtk_box_pack_start(GTK_BOX(main),ui.intro,false,false,0); gtk_widget_set_margin_bottom(ui.intro,22);
   ui.stack=gtk_stack_new(); gtk_stack_set_hhomogeneous(GTK_STACK(ui.stack),true); gtk_stack_set_vhomogeneous(GTK_STACK(ui.stack),false);
   gtk_box_pack_start(GTK_BOX(main),ui.stack,false,false,0);
   // Native wrapping preserves the welcome layout at the minimum window size.
   auto welcome=gtk_box_new(GTK_ORIENTATION_VERTICAL,18);
   for (const auto paragraph:welcomeText())
   {
      auto text=label(paragraph,13); wrap(text); gtk_box_pack_start(GTK_BOX(welcome),text,false,false,0);
   }
   gtk_stack_add_named(GTK_STACK(ui.stack),welcome,"0");
   auto iso=gtk_box_new(GTK_ORIENTATION_VERTICAL,0),isoRow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
   auto pathLabel=label(tr("Source ISO image or Slax directory"),13); wrap(pathLabel);
   gtk_box_pack_start(GTK_BOX(iso),pathLabel,false,false,0); gtk_widget_set_margin_bottom(pathLabel,6);
   ui.path=gtk_entry_new(); gtk_entry_set_width_chars(GTK_ENTRY(ui.path),8);
   gtk_entry_set_activates_default(GTK_ENTRY(ui.path),true);
   g_signal_connect(ui.path,"changed",G_CALLBACK(+[](GtkEntry *entry,gpointer) { if (!ui.updating) app.setImagePath(gtk_entry_get_text(entry)); }),nullptr);
   gtk_label_set_mnemonic_widget(GTK_LABEL(pathLabel),ui.path);
   ui.browse=gtk_menu_button_new();
   auto browseLabel=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4),browseMenu=gtk_menu_new();
   gtk_widget_set_halign(browseMenu,GTK_ALIGN_END);
   gtk_box_pack_start(GTK_BOX(browseLabel),label(tr("Browse…"),13),false,false,0);
   gtk_box_pack_start(GTK_BOX(browseLabel),gtk_image_new_from_icon_name("pan-down-symbolic",GTK_ICON_SIZE_MENU),false,false,0);
   gtk_container_add(GTK_CONTAINER(ui.browse),browseLabel);
   auto isoItem=gtk_menu_item_new_with_label(tr("Source ISO image…")),directoryItem=gtk_menu_item_new_with_label(tr("Source Slax directory…"));
   gtk_menu_shell_append(GTK_MENU_SHELL(browseMenu),isoItem); gtk_menu_shell_append(GTK_MENU_SHELL(browseMenu),directoryItem);
   g_signal_connect(isoItem,"activate",G_CALLBACK(+[](GtkMenuItem *,gpointer) { app.activate(Browse); }),nullptr);
   g_signal_connect(directoryItem,"activate",G_CALLBACK(+[](GtkMenuItem *,gpointer) { app.activate(BrowseDirectory); }),nullptr);
   gtk_widget_show_all(browseMenu); gtk_menu_button_set_popup(GTK_MENU_BUTTON(ui.browse),browseMenu);
   gtk_box_pack_start(GTK_BOX(isoRow),ui.path,true,true,0); gtk_box_pack_start(GTK_BOX(isoRow),ui.browse,false,false,0);
   gtk_widget_set_size_request(ui.path,-1,35); gtk_widget_set_size_request(ui.browse,-1,35);
   gtk_box_pack_start(GTK_BOX(iso),isoRow,false,false,0);
   gtk_stack_add_named(GTK_STACK(ui.stack),iso,"1");
   auto usb=gtk_box_new(GTK_ORIENTATION_VERTICAL,10);
   ui.empty=label(tr("No suitable disks found. Connect a disk to continue."),13); wrap(ui.empty);
   gtk_box_pack_start(GTK_BOX(usb),ui.empty,false,false,0);
   ui.deviceScroll=gtk_scrolled_window_new(nullptr,nullptr); gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ui.deviceScroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
   gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(ui.deviceScroll),62);
   gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(ui.deviceScroll),true);
   ui.devices=gtk_list_box_new(); gtk_widget_set_name(ui.devices,"installer-devices"); gtk_list_box_set_selection_mode(GTK_LIST_BOX(ui.devices),GTK_SELECTION_NONE); gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(ui.devices),true);
   gtk_container_add(GTK_CONTAINER(ui.deviceScroll),ui.devices); gtk_box_pack_start(GTK_BOX(usb),ui.deviceScroll,true,true,0);
   g_signal_connect(ui.devices,"row-activated",G_CALLBACK(+[](GtkListBox *,GtkListBoxRow *row,gpointer) { app.activate(Select,static_cast<const char *>(g_object_get_data(G_OBJECT(g_object_get_data(G_OBJECT(row),"radio")),"device-id"))); }),nullptr);
   ui.erase=gtk_check_button_new_with_label(tr("Erase entire selected disk (including all other partitions on it)"));
   wrap(gtk_bin_get_child(GTK_BIN(ui.erase))); gtk_widget_set_size_request(ui.erase,-1,34); gtk_box_pack_start(GTK_BOX(usb),ui.erase,false,false,0);
   gtk_stack_add_named(GTK_STACK(ui.stack),usb,"2");
   auto writing=gtk_box_new(GTK_ORIENTATION_VERTICAL,6),result=gtk_box_new(GTK_ORIENTATION_VERTICAL,13);
   for (int i=0; i<2; i++) { ui.target[i]=label("",13); wrap(ui.target[i]); gtk_box_pack_start(GTK_BOX(i?result:writing),ui.target[i],false,false,0); }
   ui.result=gtk_drawing_area_new(); gtk_widget_set_size_request(ui.result,42,42); gtk_widget_set_halign(ui.result,GTK_ALIGN_START);
   g_signal_connect(ui.result,"draw",G_CALLBACK(drawIcon),nullptr);
   gtk_box_pack_start(GTK_BOX(result),ui.result,false,false,0); gtk_box_reorder_child(GTK_BOX(result),ui.result,0);
   auto status=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8); gtk_widget_set_margin_top(status,15); gtk_widget_set_size_request(status,-1,21);
   ui.status=label("",13),ui.percent=label("",13); gtk_widget_set_valign(ui.percent,GTK_ALIGN_START);
   singleLine(ui.status,PANGO_ELLIPSIZE_START);
   gtk_box_pack_start(GTK_BOX(status),ui.status,true,true,0); gtk_box_pack_end(GTK_BOX(status),ui.percent,false,false,0);
   gtk_box_pack_start(GTK_BOX(writing),status,false,false,0); ui.progress=gtk_progress_bar_new(); gtk_box_pack_start(GTK_BOX(writing),ui.progress,false,false,0);
   gtk_stack_add_named(GTK_STACK(ui.stack),writing,"3"); gtk_stack_add_named(GTK_STACK(ui.stack),result,"4");
   ui.message=label("",13); wrap(ui.message); gtk_label_set_yalign(GTK_LABEL(ui.message),0);
   gtk_style_context_add_class(gtk_widget_get_style_context(ui.message),"installer-message");
   ui.messageBox=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8); gtk_widget_set_margin_top(ui.messageBox,13);
   gtk_widget_set_size_request(ui.message,-1,42);
   // The metadata and check share the same completed source-validation result.
   ui.sourceCheck=gtk_drawing_area_new(); gtk_widget_set_size_request(ui.sourceCheck,16,16);
   gtk_widget_set_valign(ui.sourceCheck,GTK_ALIGN_START); setStatusIcon(ui.sourceCheck,false,16);
   g_signal_connect(ui.sourceCheck,"draw",G_CALLBACK(drawIcon),nullptr);
   gtk_box_pack_start(GTK_BOX(ui.messageBox),ui.sourceCheck,false,false,0);
   gtk_box_pack_start(GTK_BOX(ui.messageBox),ui.message,true,true,0); gtk_box_pack_start(GTK_BOX(main),ui.messageBox,false,false,0);
   gtk_box_pack_start(GTK_BOX(root),gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),false,false,0);
   auto footer=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0),brandFooter=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0),actions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
   gtk_box_pack_start(GTK_BOX(root),footer,false,false,0);
   gtk_box_pack_start(GTK_BOX(footer),brandFooter,false,true,0); gtk_box_pack_start(GTK_BOX(footer),actions,true,true,0);
   // Keep the footer status aligned with the content while the sidebar and window resize.
   auto columns=gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
   gtk_size_group_add_widget(columns,ui.rail); gtk_size_group_add_widget(columns,brandFooter); g_object_unref(columns);
   gtk_widget_set_margin_start(actions,30); gtk_widget_set_margin_end(actions,15); gtk_widget_set_margin_top(actions,11); gtk_widget_set_margin_bottom(actions,11);
   ui.footerLabel=label(tr("Slax Installer"),13); gtk_widget_set_margin_start(ui.footerLabel,15); gtk_widget_set_margin_end(ui.footerLabel,15);
   gtk_box_pack_start(GTK_BOX(brandFooter),ui.footerLabel,true,true,0);
   singleLine(ui.footerLabel);
   ui.footerStatus=label("",13); singleLine(ui.footerStatus);
   gtk_style_context_add_class(gtk_widget_get_style_context(ui.footerStatus),"installer-message");
   gtk_box_pack_start(GTK_BOX(actions),ui.footerStatus,true,true,0);
   ui.back=gtk_button_new_with_label(tr("Back")); ui.eject=gtk_button_new_with_label(tr("Eject")); ui.next=gtk_button_new_with_label(tr("Next"));
   gtk_widget_set_name(ui.next,"installer-next"); gtk_style_context_add_class(gtk_widget_get_style_context(ui.next),"suggested-action");
   gtk_widget_set_size_request(ui.next,92,35); gtk_widget_set_can_default(ui.next,true); gtk_window_set_default(GTK_WINDOW(window),ui.next);
   for (auto button:{ui.next,ui.eject,ui.back}) gtk_box_pack_end(GTK_BOX(actions),button,false,false,0);
   g_signal_connect(ui.next,"clicked",G_CALLBACK(+[](GtkButton *,gpointer) { app.activate(Next); }),nullptr);
   g_signal_connect(ui.eject,"clicked",G_CALLBACK(+[](GtkButton *,gpointer) { app.activate(Eject); }),nullptr);
   g_signal_connect(ui.back,"clicked",G_CALLBACK(+[](GtkButton *,gpointer) { app.activate(Back); }),nullptr);
   g_signal_connect(ui.erase,"toggled",G_CALLBACK(+[](GtkToggleButton *button,gpointer) { if (!ui.updating && gtk_toggle_button_get_active(button)!=app.erase) app.activate(Erase); }),nullptr);
   g_signal_connect(window,"delete-event",G_CALLBACK(+[](GtkWidget *,GdkEvent *,gpointer)->gboolean { app.activate(Close); return true; }),nullptr);
   g_signal_connect(window,"destroy",G_CALLBACK(+[](GtkWidget *,gpointer)
   {
      ui.updating=true; window=nullptr;
      if (gtk_main_level()) gtk_main_quit();
   }),nullptr);
   g_signal_connect(window,"key-press-event",G_CALLBACK(+[](GtkWidget *,GdkEventKey *event,gpointer)->gboolean { if (event->keyval==GDK_KEY_Escape && app.page!=InstallationPage) { app.activate(Close); return true; } return false; }),nullptr);
   g_signal_connect(window,"configure-event",G_CALLBACK(+[](GtkWidget *,GdkEventConfigure *size,gpointer)->gboolean
   {
      gtk_widget_set_size_request(ui.rail,std::max(175,int(size->width*0.3)),-1);
      return false;
   }),nullptr);
   guint timer=g_timeout_add(100,+[](gpointer)->gboolean
   {
      app.tick();
      if (app.indeterminate()) gtk_progress_bar_pulse(GTK_PROGRESS_BAR(ui.progress));
      return G_SOURCE_CONTINUE;
   },nullptr);
   gtk_widget_show_all(window); updateWindow(); app.startScan(); gtk_main();
   g_source_remove(timer); app.stop();
   if (window) gtk_widget_destroy(window);
   for (auto image:images) g_object_unref(image);
   g_clear_object(&ui.progressCursor);
   return 0;
}

