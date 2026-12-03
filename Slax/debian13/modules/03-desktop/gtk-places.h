/* Native GTK sidebar rows consume the same unprivileged catalogue as PCManFM. */
#include "slax-places-check.h"
#include "slax-places-labels.h"

/* Display section labels in the chooser's current locale. */
static const char *slax_places_heading(GtkPlacesSidebarSectionType section)
{
  static const char *const headings[N_SECTIONS]={
    [SECTION_COMPUTER]=N_("Places"),[SECTION_MOUNTS]=N_("Devices"),[SECTION_CLOUD]=N_("Cloud storage"),
    [SECTION_BOOKMARKS]=N_("Bookmarks"),[SECTION_OTHER_LOCATIONS]=N_("Other locations"),
    [SECTION_SLAX_SHARED]=N_("Shared folders"),[SECTION_SLAX_IMAGES]=N_("Disk images")
  };
  return headings[section] ? g_dgettext("slax-places",headings[section]) : NULL;
}

typedef struct
{
  GWeakRef sidebar,row;
  GSubprocess *process;
  GAsyncResult *result;
  char *path;
  gboolean unmount,open;
  GtkPlacesOpenFlags flags;
} SlaxPlacesJob;

/* Match catalogue identities without replacing a row under the pointer. */
static GtkWidget *slax_places_find(GtkPlacesSidebar *sidebar,const char *id)
{
  GList *rows=gtk_container_get_children(GTK_CONTAINER(sidebar->list_box));
  GtkWidget *found=NULL;
  for (GList *item=rows;item;item=item->next)
    {
      GVariant *location=g_object_get_data(G_OBJECT(item->data),"slax-location");
      const char *current;
      if (!location) continue;
      g_variant_get_child(location,0,"&s",&current);
      if (!strcmp(current,id)) { found=item->data; break; }
    }
  g_list_free(rows);
  return found;
}

/* Native Home, root and catalogue mounts must not be duplicated as bookmarks. */
static gboolean slax_places_duplicate(GtkPlacesSidebar *sidebar,GFile *file)
{
  char *path=g_file_get_path(file);
  gboolean duplicate=path && (!strcmp(path,"/") || !strcmp(path,g_get_home_dir()));
  if (path && !duplicate && sidebar->slax_snapshot)
    {
      GVariantIter iter;
      GVariant *location;
      g_variant_iter_init(&iter,sidebar->slax_snapshot);
      while ((location=g_variant_iter_next_value(&iter)))
        {
          const char *mount,*target;
          g_variant_get_child(location,6,"&s",&mount);
          g_variant_get_child(location,7,"&s",&target);
          duplicate=(*mount && !strcmp(path,mount)) || (*target && !strcmp(path,target));
          g_variant_unref(location);
          if (duplicate) break;
        }
    }
  g_free(path);
  return duplicate;
}

/* Retain current Places and bookmarks so volume refreshes never restart selection styling. */
static void slax_places_clear(GtkWidget *row,gpointer data)
{
  if (g_object_get_data(G_OBJECT(row),"slax-location")) return;
  GtkPlacesSidebar *sidebar=data;
  GtkPlacesSidebarPlaceType type;
  GtkPlacesSidebarSectionType section;
  char *uri;
  g_object_get(row,"place-type",&type,"section-type",&section,"uri",&uri,NULL);
  gboolean keep=FALSE;
  if (uri && type==PLACES_BUILT_IN && section==SECTION_COMPUTER)
    {
      char *home=get_home_directory_uri();
      keep=!strcmp(uri,home) || !strcmp(uri,"file:///");
      g_free(home);
    }
  if (uri && type==PLACES_BOOKMARK)
    {
      GFile *file=g_file_new_for_uri(uri);
      keep=_gtk_bookmarks_manager_has_bookmark(sidebar->bookmarks_manager,file);
      if (keep) keep=(!sidebar->local_only || g_file_is_native(file)) && !slax_places_duplicate(sidebar,file);
      g_object_unref(file);
    }
  g_free(uri);
  if (!keep) gtk_widget_destroy(row);
}

/* Reconcile only presentation metadata; discovery and all mount policy remain in Slax helpers. */
static void slax_places_reconcile(GtkPlacesSidebar *sidebar)
{
  if (!sidebar->slax_snapshot) return;
  GHashTable *seen=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,NULL);
  GVariantIter iter;
  GVariant *location;
  int index=0;
  g_variant_iter_init(&iter,sidebar->slax_snapshot);
  while ((location=g_variant_iter_next_value(&iter)))
    {
      const char *id,*name,*group,*icon,*path;
      g_variant_get_child(location,0,"&s",&id);
      g_variant_get_child(location,1,"&s",&name);
      g_variant_get_child(location,2,"&s",&group);
      g_variant_get_child(location,3,"&s",&icon);
      g_variant_get_child(location,6,"&s",&path);
      GtkPlacesSidebarSectionType section=SECTION_MOUNTS;
      if (!strcmp(group,"Shared folders")) section=SECTION_SLAX_SHARED;
      if (!strcmp(group,"Disk images")) section=SECTION_SLAX_IMAGES;
      GIcon *image=g_themed_icon_new(icon);
      GFile *file=*path?g_file_new_for_path(path):NULL;
      char *uri=file?g_file_get_uri(file):NULL;
      GtkWidget *row=slax_places_find(sidebar,id);
      if (!row) row=add_place(sidebar,PLACES_SLAX_LOCATION,section,name,image,NULL,uri,NULL,NULL,NULL,NULL,index,NULL);
      g_object_set(row,"label",name,"start-icon",image,"uri",uri,"order-index",index++,NULL);
      gtk_sidebar_row_set_slax(GTK_SIDEBAR_ROW(row),location,g_object_get_data(G_OBJECT(row),"slax-operation"));
      gtk_list_box_row_changed(GTK_LIST_BOX_ROW(row));
      g_hash_table_add(seen,g_strdup(id));
      g_object_unref(image);g_clear_object(&file);g_free(uri);g_variant_unref(location);
    }
  GList *rows=gtk_container_get_children(GTK_CONTAINER(sidebar->list_box));
  for (GList *item=rows;item;item=item->next)
    {
      GVariant *current=g_object_get_data(G_OBJECT(item->data),"slax-location");
      const char *id;
      if (!current) continue;
      g_variant_get_child(current,0,"&s",&id);
      if (!g_hash_table_contains(seen,id)) gtk_widget_destroy(item->data);
    }
  g_list_free(rows);g_hash_table_unref(seen);
}

/* Keep operation text readable while kernel/provider notifications settle. */
static gboolean slax_places_finished(gpointer data)
{
  SlaxPlacesJob *job=data;
  GtkPlacesSidebar *sidebar=g_weak_ref_get(&job->sidebar);
  GtkSidebarRow *row=g_weak_ref_get(&job->row);
  if (sidebar && !sidebar->slax_process) g_clear_object(&sidebar);
  char *output=NULL,*message=NULL;
  GError *error=NULL;
  gboolean success=g_subprocess_communicate_utf8_finish(job->process,job->result,&output,&message,&error);
  success=success && g_subprocess_get_successful(job->process);
  gboolean selected=sidebar && row && gtk_list_box_get_selected_row(GTK_LIST_BOX(sidebar->list_box))==GTK_LIST_BOX_ROW(row);
  gboolean opened=success && output && *output;
  if (sidebar && success)
    {
      if (job->unmount && sidebar->current_location)
        {
          GFile *root=g_file_new_for_path(job->path);
          gboolean current=g_file_equal(sidebar->current_location,root) || g_file_has_prefix(sidebar->current_location,root);
          g_object_unref(root);
          if (current)
            {
              GFile *home=g_file_new_for_path(g_get_home_dir());
              emit_open_location(sidebar,home,GTK_PLACES_OPEN_NORMAL);
              g_object_unref(home);
            }
        }
      else if (job->open && selected && opened)
        {
          GVariant *path=g_variant_parse(G_VARIANT_TYPE_STRING,output,NULL,NULL,&error);
          if (path)
            {
              GFile *file=g_file_new_for_path(g_variant_get_string(path,NULL));
              emit_open_location(sidebar,file,job->flags);
              g_object_unref(file);g_variant_unref(path);
            }
          else success=FALSE;
        }
    }
  if (sidebar && row && gtk_widget_get_parent(GTK_WIDGET(row))==sidebar->list_box)
    {
      g_object_set_data(G_OBJECT(row),"slax-operation",NULL);
      gtk_sidebar_row_set_slax(row,g_object_get_data(G_OBJECT(row),"slax-location"),NULL);
    }
  if (sidebar)
    {
      if (!success && (selected || !job->open)) emit_show_error_message(sidebar,job->unmount?slax_places_text("Unable to unmount the filesystem"):slax_places_text("Unable to mount the filesystem"),error?error->message:slax_places_text(message));
    }
  g_free(output);g_free(message);g_clear_error(&error);
  g_clear_object(&row);g_clear_object(&sidebar);
  g_weak_ref_clear(&job->row);g_weak_ref_clear(&job->sidebar);
  g_object_unref(job->process);g_object_unref(job->result);g_free(job->path);g_free(job);
  return G_SOURCE_REMOVE;
}

/* The helper runs asynchronously; closing a chooser never keeps its sidebar alive. */
static void slax_places_mount_done(GObject *process,GAsyncResult *result,gpointer data)
{
  SlaxPlacesJob *job=data;
  job->result=g_object_ref(result);
  g_timeout_add(500,slax_places_finished,job);
}

/* Keyboard actions use the focused row even while a different folder is selected. */
static GtkListBoxRow *slax_places_keyboard_row(GtkPlacesSidebar *sidebar)
{
  GtkWidget *focus=gtk_container_get_focus_child(GTK_CONTAINER(sidebar->list_box));
  if (focus && g_object_get_data(G_OBJECT(focus),"slax-location")) return GTK_LIST_BOX_ROW(focus);
  return gtk_list_box_get_selected_row(GTK_LIST_BOX(sidebar->list_box));
}

/* A row opens its location; its real child button mounts or unmounts without selecting it. */
static void slax_places_activate(GtkSidebarRow *row,GtkPlacesOpenFlags flags,gboolean action)
{
  GVariant *location=g_object_get_data(G_OBJECT(row),"slax-location");
  const char *path,*reason;
  g_variant_get_child(location,6,"&s",&path);
  g_variant_get_child(location,8,"&s",&reason);
  if (action && *reason) return;
  GtkPlacesSidebar *sidebar;
  g_object_get(row,"sidebar",&sidebar,NULL);
  if (!action && !*path) emit_open_location(sidebar,NULL,flags);
  if (g_object_get_data(G_OBJECT(row),"slax-operation")) {g_object_unref(sidebar);return;}
  if (!action && *path)
    {
      GFile *file=g_file_new_for_path(path);
      emit_open_location(sidebar,file,flags);
      g_object_unref(file);g_object_unref(sidebar);
      return;
    }
  const char *operation=action && *path?"unmount":"mount";
  GError *error=NULL;
  GSubprocess *process=slax_places_command(location,operation,&error);
  if (!process)
    {
      emit_show_error_message(sidebar,slax_places_text("Unable to access the filesystem"),error->message);
      g_error_free(error);g_object_unref(sidebar);
      return;
    }
  SlaxPlacesJob *job=g_new0(SlaxPlacesJob,1);
  g_weak_ref_init(&job->sidebar,sidebar);g_weak_ref_init(&job->row,row);
  job->process=process;job->path=g_strdup(path);job->unmount=action && *path;job->open=!action;job->flags=flags;
  g_object_set_data(G_OBJECT(row),"slax-operation",(gpointer)operation);
  gtk_sidebar_row_set_slax(row,location,operation);
  g_subprocess_communicate_utf8_async(process,NULL,NULL,slax_places_mount_done,job);
  g_object_unref(sidebar);
}

static void slax_places_read(GtkPlacesSidebar *sidebar);

/* Parse complete immutable snapshots on GTK's thread, keeping probing outside the application. */
static void slax_places_received(GObject *stream,GAsyncResult *result,gpointer data)
{
  GWeakRef *weak=data;
  GtkPlacesSidebar *sidebar=g_weak_ref_get(weak);
  GError *error=NULL;
  char *line=g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(stream),result,NULL,&error);
  g_weak_ref_clear(weak);g_free(weak);
  if (sidebar && sidebar->slax_process && line)
    {
      GVariant *snapshot=g_variant_parse(G_VARIANT_TYPE("a(sssssssss)"),line,NULL,NULL,&error);
      if (snapshot)
        {
          if (!sidebar->slax_snapshot || !g_variant_equal(sidebar->slax_snapshot,snapshot))
            {
              g_clear_pointer(&sidebar->slax_snapshot,g_variant_unref);
              sidebar->slax_snapshot=g_variant_ref(snapshot);
              update_places(sidebar);
            }
          g_variant_unref(snapshot);
        }
      slax_places_read(sidebar);
    }
  if (error && !g_error_matches(error,G_IO_ERROR,G_IO_ERROR_CANCELLED)) g_warning("Cannot read filesystem locations: %s",error->message);
  g_clear_error(&error);g_free(line);g_clear_object(&sidebar);
}

/* Weak asynchronous ownership permits immediate watcher cleanup when the chooser closes. */
static void slax_places_read(GtkPlacesSidebar *sidebar)
{
  GWeakRef *weak=g_new0(GWeakRef,1);
  g_weak_ref_init(weak,sidebar);
  g_data_input_stream_read_line_async(sidebar->slax_stream,G_PRIORITY_DEFAULT,sidebar->slax_cancel,slax_places_received,weak);
}

/* Only file-chooser sidebars use the Slax catalogue; other GTK sidebar clients stay native. */
void gtk_places_sidebar_enable_slax(GtkPlacesSidebar *sidebar)
{
  GError *error=NULL;
  sidebar->slax_process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE,&error,"/usr/libexec/slax-places","--watch",NULL);
  if (!sidebar->slax_process)
    {
      g_warning("Cannot start filesystem discovery: %s",error->message);g_error_free(error);
      return;
    }
  sidebar->slax_cancel=g_cancellable_new();
  sidebar->slax_stream=g_data_input_stream_new(g_subprocess_get_stdout_pipe(sidebar->slax_process));
  sidebar->show_recent=FALSE;sidebar->show_recent_set=TRUE;
  gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(sidebar)),"slax-places");
  gtk_widget_set_size_request(GTK_WIDGET(sidebar),230,-1);
  slax_places_read(sidebar);
  update_places(sidebar);
}
