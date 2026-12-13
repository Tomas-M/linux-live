/* The action bar stays in place while one drive-bound password form opens below it. */
typedef struct { const char *op, *caption, *confirm, *hint; GtkWidget *button; } EncryptionAction;
enum { ENCRYPT_CHANGES, DECRYPT_CHANGES, CHANGE_PASSWORD };
static EncryptionAction crypto_choices[]={
    {"storage.encrypt",N_("Encrypt"),N_("Start encryption"),N_("Slax will also encrypt every saved state already on this drive. At startup, use this password to open your current changes or an earlier saved state."),NULL},
    {"storage.decrypt",N_("Decrypt"),N_("Start decryption"),N_("Decryption removes password protection from your saved changes."),NULL},
    {"storage.password",N_("Change password"),N_("Save password"),N_("Enter your current password and choose a new one."),NULL}
};
static EncryptionAction *crypto_edit;
static char *crypto_target, *crypto_problem;
static GtkWidget *popup_crypto_row, *crypto_scope, *crypto_details, *crypto_progress, *crypto_feedback;
static GtkWidget *crypto_editor, *crypto_hint, *crypto_error, *crypto_commit, *crypto_cancel;
static GtkWidget *crypto_bar, *crypto_setup;
static guint crypto_fit_source;
static GtkWidget *crypto_captions[3], *crypto_entries[3];
static Location popup_crypto, crypto_storage, crypto_status;

/* Give wrapped native labels the same logical line boxes as the approved layout. */
static GtkWidget *crypto_label(const char *text, const char *style, double line_height)
{
    GtkWidget *widget=paragraph(text);
    gtk_label_set_max_width_chars(GTK_LABEL(widget),1);
    pango_context_set_round_glyph_positions(gtk_widget_get_pango_context(widget),FALSE);
    PangoAttrList *attrs=pango_attr_list_new();
    pango_attr_list_insert(attrs,pango_attr_line_height_new_absolute(round(line_height*PANGO_SCALE)));
    if (!g_strcmp0(style,"title")) pango_attr_list_insert(attrs,pango_attr_letter_spacing_new(-0.36*PANGO_SCALE));
    gtk_label_set_attributes(GTK_LABEL(widget),attrs);pango_attr_list_unref(attrs);
    if (style) gtk_style_context_add_class(gtk_widget_get_style_context(widget),style);
    return widget;
}

/* Disable submission until every required password is valid and the new pair matches. */
static void validate_encryption(gboolean compare)
{
    if (!crypto_edit) return;
    gboolean complete=TRUE,invalid=FALSE;
    for (guint i=0;i<G_N_ELEMENTS(crypto_entries);i++)
    {
        if (!gtk_widget_get_visible(crypto_entries[i])) continue;
        const char *value=gtk_entry_get_text(GTK_ENTRY(crypto_entries[i]));
        if (!*value) complete=FALSE;
        else if (!valid_password(value)) invalid=TRUE;
    }
    const char *repeat=gtk_entry_get_text(GTK_ENTRY(crypto_entries[2]));
    gboolean mismatch=gtk_widget_get_visible(crypto_entries[2]) && *repeat && strcmp(repeat,gtk_entry_get_text(GTK_ENTRY(crypto_entries[1])));
    const char *error=NULL;
    if (invalid) error=_("Use up to 1024 bytes without control characters per password.");
    else if (mismatch && (compare || gtk_widget_get_visible(crypto_error))) error=_("The new passwords do not match.");
    set_label(crypto_error,error);gtk_widget_set_visible(crypto_error,error!=NULL);
    gtk_widget_set_sensitive(crypto_commit,complete && !invalid && !mismatch && gtk_widget_is_sensitive(crypto_edit->button));
}

/* A correction replaces any earlier broker diagnostic. */
static void crypto_changed(GtkEditable *entry, gpointer data)
{
    (void)entry;(void)data;
    if (crypto_problem) {g_clear_pointer(&crypto_problem,g_free);update_encryption(store());}
    validate_encryption(FALSE);
}

/* Report a mismatched confirmation after the user leaves that field. */
static gboolean crypto_focus_out(GtkWidget *entry, GdkEventFocus *event, gpointer data)
{
    (void)entry;(void)event;(void)data;validate_encryption(TRUE);return FALSE;
}

/* Enter advances through the fields and leaves the final keyboard choice on Cancel. */
static void crypto_advance(GtkEntry *entry, gpointer data)
{
    (void)entry;
    for (guint i=GPOINTER_TO_UINT(data)+1;i<G_N_ELEMENTS(crypto_entries);i++)
        if (gtk_widget_get_visible(crypto_entries[i])) {gtk_widget_grab_focus(crypto_entries[i]);return;}
    gtk_widget_grab_focus(crypto_cancel);
}

/* Clear masked inputs whenever the action, target or window changes. */
static void close_crypto_editor(void)
{
    if (!crypto_edit) return;
    gtk_style_context_remove_class(gtk_widget_get_style_context(crypto_edit->button),"chosen");
    crypto_edit=NULL;g_clear_pointer(&crypto_target,g_free);
    gtk_window_set_default(GTK_WINDOW(encryption_window),NULL);
    for (guint i=0;i<G_N_ELEMENTS(crypto_entries);i++) gtk_entry_set_text(GTK_ENTRY(crypto_entries[i]),"");
    gtk_widget_hide(crypto_editor);gtk_widget_hide(crypto_error);
}

/* Drop messages and credentials associated with the previous view of the store. */
static void reset_encryption(void)
{
    g_clear_pointer(&crypto_problem,g_free);password_changed_until=0;close_crypto_editor();
}

/* Clicking an action again or Cancel folds the form back into the action bar. */
static void crypto_choose(GtkButton *button_widget, gpointer data)
{
    (void)button_widget;
    EncryptionAction *choice=data,*previous=crypto_edit;
    reset_encryption();
    if (choice && choice!=previous && selected && gtk_widget_is_sensitive(choice->button))
    {
        crypto_edit=choice;crypto_target=g_strdup(selected);
        gtk_style_context_add_class(gtk_widget_get_style_context(choice->button),"chosen");
        set_label(crypto_hint,_(choice->hint));gtk_button_set_label(GTK_BUTTON(crypto_commit),_(choice->confirm));
        for (guint i=0;i<G_N_ELEMENTS(crypto_entries);i++)
        {
            gboolean visible=i==0 ? choice!=&crypto_choices[ENCRYPT_CHANGES] : choice!=&crypto_choices[DECRYPT_CHANGES];
            gtk_widget_set_visible(crypto_captions[i],visible);gtk_widget_set_visible(crypto_entries[i],visible);
        }
        gtk_widget_show(crypto_editor);
        gtk_window_set_default(GTK_WINDOW(encryption_window),crypto_cancel);
        gtk_widget_grab_focus(crypto_entries[choice==&crypto_choices[ENCRYPT_CHANGES] ? 1 : 0]);
    }
    else if (previous) gtk_widget_grab_focus(previous->button);
    update_encryption(store());
}

/* Submit the same raw password payload as the CLI, bound to the displayed store. */
static void crypto_submit(GtkButton *button_widget, gpointer data)
{
    (void)button_widget;(void)data;
    if (!crypto_edit || g_strcmp0(crypto_target,selected)) return;
    validate_encryption(TRUE);
    if (!gtk_widget_is_sensitive(crypto_commit)) return;
    const char *current=gtk_entry_get_text(GTK_ENTRY(crypto_entries[0])),*next=gtk_entry_get_text(GTK_ENTRY(crypto_entries[1]));
    char *input;
    if (crypto_edit==&crypto_choices[CHANGE_PASSWORD]) input=g_strconcat(current,"\n",next,NULL);
    else input=g_strdup(crypto_edit==&crypto_choices[DECRYPT_CHANGES] ? current : next);
    JsonObject *request=command(crypto_edit->op,FALSE);
    json_object_set_string_member(request,"storeId",crypto_target);
    g_clear_pointer(&crypto_problem,g_free);queue_command(request,TRUE,input);
}

/* Show broker errors inside this window and keep the new password available for a retry. */
static void encryption_result(Request *request, const char *error)
{
    if (g_strcmp0(selected,request->store)) return;
    if (!error && !strcmp(request->op,"storage.password")) password_changed_until=g_get_monotonic_time()+5*G_USEC_PER_SEC;
    if (!gtk_widget_get_visible(encryption_window)) return;
    if (crypto_edit && !strcmp(request->op,crypto_edit->op))
    {
        if (!error) close_crypto_editor();
        else if (crypto_edit!=&crypto_choices[ENCRYPT_CHANGES]) gtk_entry_set_text(GTK_ENTRY(crypto_entries[0]),"");
    }
    g_free(crypto_problem);crypto_problem=g_strdup(error);
}

/* Refresh status and action availability without rebuilding or clearing a valid open form. */
static void update_encryption(JsonObject *active)
{
    const char *mode=str(run(),"encryption");
    gboolean plain=!strcmp(mode,"plain"),encrypted=!strcmp(mode,"encrypted");
    gboolean encrypting=!strcmp(mode,"encrypting"),decrypting=!strcmp(mode,"decrypting");
    gboolean converting=encrypting || decrypting;
    gint64 percent=number(run(),"conversionPercent"),error=number(run(),"conversionError");
    gboolean measured=status_value(run(),"conversionPercent",G_TYPE_INT64) && percent>=0 && percent<=100;
    gboolean writable=active && flag(active,"writable") && !connection_error;
    gboolean ready=writable && !error && !mutating && !restart_request;
    const char *status=_("Storage status is unavailable"),*icon="",*scope=NULL;
    g_autofree char *progress=NULL,*failure=NULL;
    if (plain)
    {
        status=_("not encrypted");icon="file-lines";
        scope=_("Protect your saved files and settings with a password in case you lose this drive. Slax encrypts them while you work. Anyone can still read the original Slax system files.");
    }
    else if (encrypted)
    {
        status=_("encrypted");icon="file-shield";
        scope=_("Your password unlocks your saved files, settings and saved states at startup. Anyone can still read the original Slax system files.");
    }
    else if (converting)
    {
        status=encrypting ? _("Encrypting") : _("Decrypting");icon=encrypting ? "file-shield" : "file-lines";
        scope=encrypting ? _("Slax is encrypting your current changes and saved states. You can keep working while it finishes. The original Slax system files are readable without your password.")
                         : _("Slax is decrypting your saved changes and saved states while you work. Until it finishes, you’ll still need your password to open them at startup.");
        if (measured) {progress=g_strdup_printf("%s · %u%%",status,(unsigned)percent);status=progress;}
    }
    if (error>0 && error<=G_MAXINT)
    {
        failure=g_strdup_printf("%s · %s (%s)",status,_("Conversion paused"),g_strerror(error));status=failure;
    }
    gboolean needs_setup=state && !connection_error && !active;
    if (connection_error) {status=_("Storage service unavailable");icon="";scope=connection_error;}
    else if (!state) scope=_("Loading storage…");
    else if (needs_setup) scope=_("Enable saving on a drive and restart Slax. You can then turn encryption on or off for your saved changes in this window.");
    gtk_widget_set_visible(crypto_setup,needs_setup);
    gtk_widget_set_visible(crypto_bar,!needs_setup);
    set_label(crypto_scope,scope ? scope : status);
    set_location(&popup_crypto,status,icon);set_location(&crypto_status,status,icon);
    set_location(&crypto_storage,str(run(),"storage"),str(run(),"storageIcon"));
    gtk_widget_set_visible(crypto_details,active!=NULL);gtk_widget_set_visible(popup_crypto_row,active!=NULL);
    gboolean show_progress=active && converting && measured && !connection_error;
    gtk_widget_set_visible(crypto_progress,show_progress);
    if (show_progress) gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(crypto_progress),percent/100.0);
    const gboolean permitted[]={plain,encrypted,encrypted || encrypting};
    for (guint i=0;i<G_N_ELEMENTS(crypto_choices);i++)
    {
        EncryptionAction *choice=&crypto_choices[i];
        if (choice==crypto_edit && (!active || !permitted[i] || g_strcmp0(crypto_target,selected))) close_crypto_editor();
        gtk_widget_set_sensitive(choice->button,ready && permitted[i]);
    }
    if (crypto_edit)
    {
        for (guint i=0;i<G_N_ELEMENTS(crypto_entries);i++) gtk_editable_set_editable(GTK_EDITABLE(crypto_entries[i]),ready);
        gtk_widget_set_sensitive(crypto_cancel,!mutating);validate_encryption(FALSE);
    }
    const char *feedback=crypto_problem;
    if (!feedback && active && !connection_error && !writable) feedback=_("Storage is read-only");
    if (!feedback && mutating) feedback=_("Working…");
    if (!feedback && g_get_monotonic_time()<password_changed_until) feedback=_("Password changed.");
    set_label(crypto_feedback,feedback);gtk_widget_set_visible(crypto_feedback,feedback!=NULL);
    GtkStyleContext *style=gtk_widget_get_style_context(crypto_feedback);
    if (crypto_problem) gtk_style_context_add_class(style,"error");else gtk_style_context_remove_class(style,"error");
}

/* Request the folded height after GTK finishes the current allocation. */
static gboolean crypto_fit_height(gpointer data)
{
    crypto_fit_source=0;
    if (gtk_widget_get_mapped(encryption_window) && !gtk_window_is_maximized(GTK_WINDOW(encryption_window)))
    {
        int w,h;gtk_window_get_size(GTK_WINDOW(encryption_window),&w,&h);
        int height=gtk_widget_get_allocated_height(GTK_WIDGET(data));
        if (h>height) gtk_window_resize(GTK_WINDOW(encryption_window),w,height);
    }
    return G_SOURCE_REMOVE;
}

/* Preserve the action gaps and share the remaining field width in the mockup's 1:1.3 ratio. */
static void crypto_allocate(GtkWidget *body, GtkAllocation *area, gpointer data)
{
    (void)data;
    int width=MAX(0,(area->width-28-9)*10/23);
    for (guint i=0;i<G_N_ELEMENTS(crypto_captions);i++) gtk_widget_set_size_request(crypto_captions[i],width,-1);
    int column=0,row=0,used=0;
    for (guint i=0;i<G_N_ELEMENTS(crypto_choices);i++)
    {
        GtkWidget *item=crypto_choices[i].button;
        int natural,x,y;gtk_widget_get_preferred_width(item,NULL,&natural);
        if (column && used+natural>area->width-28) {row++;column=0;used=0;}
        gtk_container_child_get(GTK_CONTAINER(crypto_bar),item,"left-attach",&x,"top-attach",&y,NULL);
        if (x!=column || y!=row) gtk_container_child_set(GTK_CONTAINER(crypto_bar),item,"left-attach",column,"top-attach",row,NULL);
        used+=natural+6;column++;
    }
    if (!crypto_fit_source) crypto_fit_source=g_idle_add(crypto_fit_height,body);
}

/* Escape closes the inline editor before it closes the tool window. */
static gboolean crypto_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    if (event->keyval==GDK_KEY_Escape && crypto_edit)
    {
        if (gtk_widget_is_sensitive(crypto_cancel)) gtk_button_clicked(GTK_BUTTON(crypto_cancel));
        return TRUE;
    }
    return window_key(widget,event,data);
}

/* Build the A3 action bar, two aligned detail rows and the in-place password editor. */
static void make_encryption_window(void)
{
    encryption_window=gtk_window_new(GTK_WINDOW_TOPLEVEL);gtk_widget_set_name(encryption_window,"slax-status-encryption");
    gtk_window_set_title(GTK_WINDOW(encryption_window),_("Encryption"));gtk_window_set_icon_name(GTK_WINDOW(encryption_window),"slax-status");
    gtk_window_set_wmclass(GTK_WINDOW(encryption_window),"slax-status","slax-status");
    gtk_window_set_position(GTK_WINDOW(encryption_window),GTK_WIN_POS_CENTER);
    g_signal_connect(encryption_window,"delete-event",G_CALLBACK(gtk_widget_hide_on_delete),NULL);
    g_signal_connect_swapped(encryption_window,"hide",G_CALLBACK(reset_encryption),NULL);
    g_signal_connect(encryption_window,"key-press-event",G_CALLBACK(crypto_key),NULL);
    GtkWidget *body=box(GTK_ORIENTATION_VERTICAL,0);gtk_widget_set_valign(body,GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(body),"crypto-body");gtk_container_add(GTK_CONTAINER(encryption_window),body);
    pack(body,crypto_label(_("Encryption for saved changes"),"title",24),FALSE);
    crypto_scope=crypto_label("","scope",20.3);gtk_widget_set_margin_top(crypto_scope,7);pack(body,crypto_scope,FALSE);
    crypto_details=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(crypto_details),15);gtk_grid_set_row_spacing(GTK_GRID(crypto_details),4);
    gtk_widget_set_margin_top(crypto_details,12);pack(body,crypto_details,FALSE);
    const char *headings[]={_("Status"),_("Stored on")};Location *locations[]={&crypto_status,&crypto_storage};
    for (guint i=0;i<G_N_ELEMENTS(locations);i++)
    {
        Location *value=locations[i];value->heading=gtk_label_new(headings[i]);gtk_label_set_xalign(GTK_LABEL(value->heading),0);
        gtk_style_context_add_class(gtk_widget_get_style_context(value->heading),"detail-heading");
        gtk_grid_attach(GTK_GRID(crypto_details),value->heading,0,i,1,1);
        GtkWidget *row=box(GTK_ORIENTATION_HORIZONTAL,7);gtk_widget_set_hexpand(row,TRUE);gtk_widget_set_size_request(row,-1,21);
        value->icon=gtk_image_new();gtk_image_set_pixel_size(GTK_IMAGE(value->icon),16);gtk_widget_set_no_show_all(value->icon,TRUE);
        value->text=paragraph("");gtk_label_set_max_width_chars(GTK_LABEL(value->text),1);pack(row,value->icon,FALSE);pack(row,value->text,TRUE);
        gtk_grid_attach(GTK_GRID(crypto_details),row,1,i,1,1);
    }
    crypto_progress=gtk_progress_bar_new();gtk_widget_set_margin_top(crypto_progress,9);pack(body,crypto_progress,FALSE);
    GtkWidget *rule=gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);gtk_widget_set_margin_top(rule,13);gtk_widget_set_margin_bottom(rule,12);pack(body,rule,FALSE);
    crypto_feedback=crypto_label("","notice",18.85);gtk_widget_set_margin_bottom(crypto_feedback,8);pack(body,crypto_feedback,FALSE);
    crypto_setup=primary_button(_("Saved states"),"manager");
    gtk_widget_set_halign(crypto_setup,GTK_ALIGN_START);pack(body,crypto_setup,FALSE);
    crypto_bar=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(crypto_bar),6);gtk_grid_set_row_spacing(GTK_GRID(crypto_bar),6);
    gtk_widget_set_halign(crypto_bar,GTK_ALIGN_START);pack(body,crypto_bar,FALSE);
    for (guint i=0;i<G_N_ELEMENTS(crypto_choices);i++)
    {
        EncryptionAction *choice=&crypto_choices[i];choice->button=button(_(choice->caption),NULL,NULL);
        if (i==ENCRYPT_CHANGES) gtk_style_context_add_class(gtk_widget_get_style_context(choice->button),"primary-action");
        gtk_grid_attach(GTK_GRID(crypto_bar),choice->button,0,i,1,1);
        gtk_widget_set_halign(choice->button,GTK_ALIGN_START);
        g_signal_connect(choice->button,"clicked",G_CALLBACK(crypto_choose),choice);
    }
    crypto_editor=box(GTK_ORIENTATION_VERTICAL,0);gtk_widget_set_margin_top(crypto_editor,11);pack(body,crypto_editor,FALSE);
    rule=gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);gtk_widget_set_margin_bottom(rule,10);pack(crypto_editor,rule,FALSE);
    crypto_hint=crypto_label("","hint",18.85);gtk_widget_set_margin_bottom(crypto_hint,8);pack(crypto_editor,crypto_hint,FALSE);
    GtkWidget *grid=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(grid),9);gtk_grid_set_row_spacing(GTK_GRID(grid),6);pack(crypto_editor,grid,FALSE);
    const char *names[]={_("Current password"),_("New password"),_("Confirm new password")};
    for (guint i=0;i<G_N_ELEMENTS(crypto_entries);i++)
    {
        crypto_captions[i]=crypto_label(names[i],NULL,18.2);gtk_grid_attach(GTK_GRID(grid),crypto_captions[i],0,i,1,1);
        GtkWidget *input=crypto_entries[i]=gtk_entry_new();gtk_widget_set_hexpand(input,TRUE);gtk_entry_set_width_chars(GTK_ENTRY(input),5);
        gtk_entry_set_visibility(GTK_ENTRY(input),FALSE);gtk_entry_set_input_purpose(GTK_ENTRY(input),GTK_INPUT_PURPOSE_PASSWORD);
        atk_object_set_name(gtk_widget_get_accessible(input),names[i]);gtk_label_set_mnemonic_widget(GTK_LABEL(crypto_captions[i]),input);
        gtk_grid_attach(GTK_GRID(grid),input,1,i,1,1);
        g_signal_connect(input,"changed",G_CALLBACK(crypto_changed),NULL);
        g_signal_connect(input,"activate",G_CALLBACK(crypto_advance),GUINT_TO_POINTER(i));
    }
    g_signal_connect(crypto_entries[2],"focus-out-event",G_CALLBACK(crypto_focus_out),NULL);
    crypto_error=crypto_label("","error",18.85);gtk_widget_set_margin_top(crypto_error,5);pack(crypto_editor,crypto_error,FALSE);
    GtkWidget *confirm=box(GTK_ORIENTATION_HORIZONTAL,6);gtk_widget_set_halign(confirm,GTK_ALIGN_END);gtk_widget_set_margin_top(confirm,10);pack(crypto_editor,confirm,FALSE);
    crypto_commit=primary_button("",NULL);crypto_cancel=button(_("Cancel"),NULL,NULL);gtk_widget_set_can_default(crypto_cancel,TRUE);
    pack(confirm,crypto_commit,FALSE);pack(confirm,crypto_cancel,FALSE);
    g_signal_connect(crypto_commit,"clicked",G_CALLBACK(crypto_submit),NULL);
    g_signal_connect(crypto_cancel,"clicked",G_CALLBACK(crypto_choose),NULL);
    g_signal_connect(body,"size-allocate",G_CALLBACK(crypto_allocate),NULL);
    gtk_widget_show_all(body);gtk_widget_hide(crypto_editor);gtk_widget_hide(crypto_error);
}

/* Load the dialog typeface on first use and size the window for the tray's monitor. */
static void show_encryption(void)
{
    GdkDisplay *screen=gtk_widget_get_display(encryption_window);
    GdkMonitor *monitor=tray ? gdk_display_get_monitor_at_window(screen,gtk_widget_get_window(tray)) : gdk_display_get_monitor(screen,0);
    GdkRectangle area;gdk_monitor_get_workarea(monitor,&area);
    int width=MIN(435,MAX(1,area.width-8));
    gtk_widget_set_size_request(gtk_bin_get_child(GTK_BIN(encryption_window)),width,-1);
    if (!gtk_widget_get_realized(encryption_window))
    {
        PangoFontMap *fonts=pango_cairo_font_map_get_default();
        pango_font_map_add_font_file(fonts,"/usr/share/slax/status-fonts/selawk.ttf",NULL);
        pango_font_map_add_font_file(fonts,"/usr/share/slax/status-fonts/selawksb.ttf",NULL);
        gtk_window_set_default_size(GTK_WINDOW(encryption_window),width,1);
    }
    gtk_window_present(GTK_WINDOW(encryption_window));
}
