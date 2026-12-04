#ifndef SLAX_GREETER_H
#define SLAX_GREETER_H

#include <gtk/gtk.h>
#include <librsvg/rsvg.h>
#include <stdint.h>

#ifndef GREETER_ASSETS
#define GREETER_ASSETS "/usr/share/slax/greeter"
#endif
#ifndef GREETER_WALLPAPER
#define GREETER_WALLPAPER "/usr/share/wallpapers/slax_wallpaper.jpg"
#endif
#ifndef GREETER_LOCALE_CONF
#define GREETER_LOCALE_CONF "/etc/locale.conf"
#endif
#define GREETER_RUNTIME_LOCALE_CONF "/run/slax-greeter/locale.conf"

#define INK 0xf4f9efff
#define MUTED 0xc0d0c0ff
#define LINE 0xf0fff333
#define SURFACE 0xefffef0d
#define FIELD 0x06171163
#define PRIMARY 0xd7edb5ff
#define BUTTON_INK 0x193224ff
#define PRIMARY_BORDER 0xdff1c4ff

enum Control { ROOT, GUEST, OTHER, USERNAME, PASSWORD, EYE, SIGN_IN, BACK, KEYBOARD, POWER, RESTART, SHUT_DOWN, CONTROL_COUNT };
enum Page { LANGUAGES, ACCOUNTS, CREDENTIALS };
enum Copy {
   PICKER, TITLE, ROOT_DESCRIPTION, GUEST_DESCRIPTION, OTHER_ACCOUNT, USER_LABEL, PASSWORD_LABEL,
   SUBMIT_LABEL, BACK_LABEL, SHOW_PASSWORD, HIDE_PASSWORD, USER_REQUIRED, PASSWORD_REQUIRED,
   RESTART_LABEL, SHUT_DOWN_LABEL, COPY_COUNT
};

typedef struct { double x, y, w, h; } Rect;
typedef struct { GtkWidget *widget; Rect box; } Control;
typedef struct { double from; gint64 start; gboolean hot; } Hover;
typedef struct {
   char *locale, *tag, *name, *copy[COPY_COUNT];
   int shortcut;
   Control control;
   Hover heading;
} Language;

typedef struct {
   GtkWidget *window, *canvas, *controls;
   Control buttons[CONTROL_COUNT];
   GArray *languages;
   unsigned language, english, title;
   gint64 title_start;
   enum Page page;
   Hover account_hover[2], account_border[2], back_hover;
   gboolean power, motion, fading_panel;
   int activating;
   double opacity, blackout;
   const char *status;
   gboolean error;
   GdkRectangle monitor;
   double scale, quick_size, role_height[2];
   Rect brand, panel, identity, heading, language_title, extra, menu, feedback;
   cairo_surface_t *background, *blurred;
   GdkPixbuf *wallpaper, *clover, *wordmark;
   RsvgHandle *icons;
   PangoLayout *text;
} Scene;

static inline Language *language_at(Scene *s, unsigned index)
{
   return &g_array_index(s->languages,Language,index);
}

static inline const char *copy(Scene *s, enum Copy id)
{
   return language_at(s,s->language)->copy[id];
}

void arrange_scene(Scene *scene);
gboolean draw_scene(GtkWidget *widget, cairo_t *cr, Scene *scene);
double ease(double fraction, double x1, double y1, double x2, double y2);
double hover_value(Hover hover, gint64 now, int duration);
void render_background(Scene *scene, int width, int height);
void color(cairo_t *cr, uint32_t rgba);
void frame(cairo_t *cr, Rect rect, double radius, uint32_t fill, uint32_t border, double scale);
void shadow(cairo_t *cr, Rect rect, double radius, double y, double blur, uint32_t rgba);
void glass(Scene *scene, cairo_t *cr, Rect rect, double radius, uint32_t fill, uint32_t border);
void image_in(cairo_t *cr, GdkPixbuf *image, Rect rect, gboolean mask);
void symbol(Scene *scene, cairo_t *cr, const char *name, Rect rect, uint32_t rgba);
double line(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
            double size, gboolean bold, double tracking, uint32_t rgba, gboolean center, gboolean underline);
double paragraph(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
                 double size, double height, gboolean bold, double tracking, uint32_t rgba, gboolean center);
void title_shadow(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
                  double size, double height, double tracking);

#endif
