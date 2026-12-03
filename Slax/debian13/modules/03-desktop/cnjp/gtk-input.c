#include <gtk/gtk.h>
#include <gtk/gtkimmodule.h>

typedef struct
{
   GtkIMContextSimple simple;
   GtkIMContext *xim;
   GdkWindow *window;
   const GdkEventKey *key;
   gboolean plain_key, focused;
} SlaxInput;

typedef GtkIMContextSimpleClass SlaxInputClass;
G_DEFINE_DYNAMIC_TYPE(SlaxInput, slax_input, GTK_TYPE_IM_CONTEXT_SIMPLE)

// XIM delivers composed text as a synthetic key without a hardware keycode.
static void commit(GtkIMContext *xim, const char *text, gpointer data)
{
   (void)xim;
   SlaxInput *self=data;
   if (self->key && self->key->hardware_keycode) self->plain_key=TRUE;
   else g_signal_emit_by_name(self, "commit", text);
}

// Reuse GTK's XIM transport, including its event routing for nested editor windows.
static void set_window(GtkIMContext *context, GdkWindow *window)
{
   SlaxInput *self=(SlaxInput *)context;
   g_set_object(&self->window, window);
   if (window && !self->xim)
   {
      self->xim=gtk_im_multicontext_new();
      gtk_im_multicontext_set_context_id(GTK_IM_MULTICONTEXT(self->xim), "xim");
      g_signal_connect(self->xim, "commit", G_CALLBACK(commit), self);
      if (self->focused) gtk_im_context_focus_in(self->xim);
   }
   if (!self->xim) return;
   gtk_im_context_set_client_window(self->xim, window);
}

// XIM expects the caret in X11 pixels.
static void set_caret(GtkIMContext *context, GdkRectangle *area)
{
   SlaxInput *self=(SlaxInput *)context;
   if (!self->xim) return;
   int scale=self->window ? gdk_window_get_scale_factor(self->window) : 1;
   GdkRectangle spot={area->x*scale, area->y*scale, area->width*scale, area->height*scale};
   gtk_im_context_set_cursor_location(self->xim, &spot);
}

// Forward field focus and clear pending native composition when leaving a field.
static void focus_in(GtkIMContext *context)
{
   SlaxInput *self=(SlaxInput *)context;
   self->focused=TRUE;
   if (self->xim) gtk_im_context_focus_in(self->xim);
}

static void focus_out(GtkIMContext *context)
{
   SlaxInput *self=(SlaxInput *)context;
   self->focused=FALSE;
   if (self->xim) gtk_im_context_focus_out(self->xim);
   GTK_IM_CONTEXT_CLASS(slax_input_parent_class)->reset(context);
}

// Reset both input contexts on an application reset.
static void reset(GtkIMContext *context)
{
   SlaxInput *self=(SlaxInput *)context;
   if (self->xim) gtk_im_context_reset(self->xim);
   GTK_IM_CONTEXT_CLASS(slax_input_parent_class)->reset(context);
}

// Let GTK Simple handle ordinary keys, Compose and Unicode entry.
static gboolean filter_key(GtkIMContext *context, GdkEventKey *key)
{
   SlaxInput *self=(SlaxInput *)context;
   if (self->xim)
   {
      self->key=key;
      self->plain_key=FALSE;
      gboolean handled=gtk_im_context_filter_keypress(self->xim, key);
      self->key=NULL;
      if (handled && !self->plain_key) return TRUE;
   }
   return GTK_IM_CONTEXT_CLASS(slax_input_parent_class)->filter_keypress(context, key);
}

// Release the native context with its wrapper.
static void finalize(GObject *object)
{
   SlaxInput *self=(SlaxInput *)object;
   g_clear_object(&self->xim);
   g_clear_object(&self->window);
   G_OBJECT_CLASS(slax_input_parent_class)->finalize(object);
}

// Extend the built-in GTK context through its normal input module interface.
static void slax_input_class_init(SlaxInputClass *klass)
{
   GtkIMContextClass *context=GTK_IM_CONTEXT_CLASS(klass);
   context->set_client_window=set_window;
   context->focus_in=focus_in;
   context->focus_out=focus_out;
   context->set_cursor_location=set_caret;
   context->reset=reset;
   context->filter_keypress=filter_key;
   G_OBJECT_CLASS(klass)->finalize=finalize;
}

static void slax_input_class_finalize(SlaxInputClass *klass) { (void)klass; }
static void slax_input_init(SlaxInput *self) { (void)self; }

static const GtkIMContextInfo info={"slax-cnjp", "Slax Input Method", "", "", ""};
static const GtkIMContextInfo *const contexts[]={&info};

// Publish this input context without changing GTK's default context list.
void im_module_init(GTypeModule *module) { slax_input_register_type(module); }
void im_module_exit(void) { }
void im_module_list(const GtkIMContextInfo ***list, int *count)
{
   *list=(const GtkIMContextInfo **)contexts;
   *count=G_N_ELEMENTS(contexts);
}

GtkIMContext *im_module_create(const gchar *id)
{
   return g_str_equal(id, info.context_id) ? g_object_new(slax_input_get_type(), NULL) : NULL;
}
