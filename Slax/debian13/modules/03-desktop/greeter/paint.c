#include "greeter.h"
#include <math.h>

/* CSS colors are stored as sRGB with an alpha byte at the end. */
void color(cairo_t *cr, uint32_t rgba)
{
   cairo_set_source_rgba(cr, (rgba >> 24)/255.0, ((rgba >> 16)&255)/255.0,
                         ((rgba >> 8)&255)/255.0, (rgba&255)/255.0);
}

/* Snap the outside edges to device pixels before drawing the one-pixel ring. */
static Rect snap(Rect rect, double scale)
{
   double x=round(rect.x*scale), y=round(rect.y*scale);
   return (Rect){x/scale, y/scale, (round((rect.x+rect.w)*scale)-x)/scale,
                 (round((rect.y+rect.h)*scale)-y)/scale};
}

/* Add a CSS-style rounded rectangle to the current path. */
static void rounded(cairo_t *cr, Rect r, double radius)
{
   radius=CLAMP(radius, 0, MIN(r.w, r.h)/2);
   if (!radius) {
      cairo_rectangle(cr, r.x, r.y, r.w, r.h);
      return;
   }
   cairo_new_sub_path(cr);
   cairo_arc(cr, r.x+r.w-radius, r.y+radius, radius, -G_PI_2, 0);
   cairo_arc(cr, r.x+r.w-radius, r.y+r.h-radius, radius, 0, G_PI_2);
   cairo_arc(cr, r.x+radius, r.y+r.h-radius, radius, G_PI_2, G_PI);
   cairo_arc(cr, r.x+radius, r.y+radius, radius, G_PI, 3*G_PI_2);
   cairo_close_path(cr);
}

/* Paint an optional surface and inset border at any scene scale. */
void frame(cairo_t *cr, Rect r, double radius, uint32_t fill, uint32_t border, double scale)
{
   r=snap(r, scale);
   if (fill) {
      rounded(cr, r, radius);
      color(cr, fill);
      cairo_fill(cr);
   }
   if (border) {
      double half=.5/scale;
      rounded(cr, (Rect){r.x+half,r.y+half,r.w-2*half,r.h-2*half}, radius-half);
      color(cr, border);
      cairo_set_line_width(cr, 2*half);
      cairo_stroke(cr);
   }
}

/* Approximate the soft edge of a CSS box shadow with Gaussian coverage. */
void shadow(cairo_t *cr, Rect rect, double radius, double y, double blur, uint32_t rgba)
{
   double previous=0;
   for (int step=16; step>=-12; step--) {
      double distance=step*blur/12;
      double alpha=(rgba&255)/510.0*erfc(distance*G_SQRT2/blur);
      Rect spread={rect.x-distance, rect.y+y-distance, rect.w+2*distance, rect.h+2*distance};
      if (spread.w<=0 || spread.h<=0) break;
      rounded(cr, spread, radius+distance);
      color(cr, (rgba&~255u) | (unsigned)round(255*(alpha-previous)/(1-previous)));
      cairo_fill(cr);
      previous=alpha;
   }
}

/* Place an asset inside its viewport while preserving its intrinsic proportions. */
void image_in(cairo_t *cr, GdkPixbuf *image, Rect rect, gboolean mask)
{
   double w=gdk_pixbuf_get_width(image), h=gdk_pixbuf_get_height(image);
   double scale=MIN(rect.w/w, rect.h/h);
   cairo_save(cr);
   cairo_translate(cr, rect.x+(rect.w-w*scale)/2, rect.y+(rect.h-h*scale)/2);
   cairo_scale(cr, scale, scale);
   gdk_cairo_set_source_pixbuf(cr, image, 0, 0);
   if (mask) {
      cairo_pattern_t *alpha=cairo_pattern_reference(cairo_get_source(cr));
      color(cr, INK);
      cairo_mask(cr, alpha);
      cairo_pattern_destroy(alpha);
   } else {
      cairo_paint(cr);
   }
   cairo_restore(cr);
}

/* Render the mockup symbols in their original viewBox and current color. */
void symbol(Scene *scene, cairo_t *cr, const char *name, Rect rect, uint32_t rgba)
{
   RsvgRectangle viewport={rect.x,rect.y,rect.w,rect.h};
   cairo_save(cr);
   cairo_rectangle(cr,rect.x,rect.y,rect.w,rect.h);
   cairo_clip(cr);
   cairo_push_group(cr);
   rsvg_handle_render_layer(scene->icons, cr, name, &viewport, NULL);
   cairo_pattern_t *icon=cairo_pop_group(cr);
   color(cr, rgba);
   cairo_mask(cr, icon);
   cairo_pattern_destroy(icon);
   cairo_restore(cr);
}

/* Shape mockup text using the same families for all supported scripts. */
static PangoLayout *shape(Scene *scene, const char *string, const char *tag, double size,
                          gboolean bold, double tracking)
{
   PangoLayout *layout=scene->text;
   PangoContext *context=pango_layout_get_context(layout);
   pango_context_set_language(context, pango_language_from_string(tag ? tag : "en"));
   pango_layout_context_changed(layout);
   PangoFontDescription *font=pango_font_description_new();
   pango_font_description_set_family(font, "DejaVu Sans, Garuda, WenQuanYi Micro Hei");
   pango_font_description_set_weight(font, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
   pango_font_description_set_absolute_size(font, size*PANGO_SCALE);
   pango_layout_set_font_description(layout, font);
   pango_font_description_free(font);
   PangoAttrList *attributes=pango_attr_list_new();
   if (tracking) pango_attr_list_insert(attributes, pango_attr_letter_spacing_new(tracking*PANGO_SCALE));
   pango_layout_set_attributes(layout, attributes);
   pango_attr_list_unref(attributes);
   pango_layout_set_text(layout, string, -1);
   pango_layout_set_width(layout, -1);
   pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
   return layout;
}

/* Place the shaped line at the center of the CSS line box, including font fallback. */
double line(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
            double size, gboolean bold, double tracking, uint32_t rgba, gboolean center, gboolean underline)
{
   PangoLayout *layout=shape(scene,string,tag,size,bold,tracking);
   PangoRectangle logical;
   pango_layout_get_extents(layout, NULL, &logical);
   double width=(double)logical.width/PANGO_SCALE;
   if (!cr) return width;
   if (rect.w>0 && width>rect.w+.1) {
      pango_layout_set_width(layout, rect.w*PANGO_SCALE);
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
      pango_layout_get_extents(layout, NULL, &logical);
      width=(double)logical.width/PANGO_SCALE;
   }
   double x=rect.x+(center ? (rect.w-width)/2 : 0);
   double y=rect.y+(rect.h-(double)logical.height/PANGO_SCALE)/2-(double)logical.y/PANGO_SCALE;
   cairo_move_to(cr, x, y);
   color(cr, rgba);
   pango_cairo_show_layout(cr, layout);
   if (underline) {
      cairo_set_line_width(cr, 1/scene->scale);
      y=round((y+(double)pango_layout_get_baseline(layout)/PANGO_SCALE+3)*scene->scale)/scene->scale;
      cairo_move_to(cr, x, y+.5/scene->scale);
      cairo_line_to(cr, x+width, y+.5/scene->scale);
      cairo_stroke(cr);
   }
   return width;
}

/* Measure or draw wrapped text with the mockup's fixed line spacing. */
double paragraph(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
                 double size, double height, gboolean bold, double tracking, uint32_t rgba, gboolean center)
{
   PangoLayout *layout=shape(scene,string,tag,size,bold,tracking);
   pango_layout_set_width(layout,MAX(1,rect.w*PANGO_SCALE));
   pango_layout_set_wrap(layout,PANGO_WRAP_WORD_CHAR);
   double total=pango_layout_get_line_count(layout)*height;
   if (!cr) return total;
   color(cr,rgba);
   double y=rect.y+(rect.h-total)/2+height/2;
   for (GSList *row=pango_layout_get_lines_readonly(layout); row; row=row->next,y+=height) {
      PangoRectangle logical;
      pango_layout_line_get_extents(row->data,NULL,&logical);
      double x=rect.x+(center ? (rect.w-logical.width/(double)PANGO_SCALE)/2 : 0);
      cairo_move_to(cr,x,y-(logical.y+logical.height/2.)/PANGO_SCALE);
      pango_cairo_show_layout_line(cr,row->data);
   }
   return total;
}

/* Blur one direction of an alpha mask with a sliding window. */
static void blur_alpha(uint8_t *dst, const uint8_t *src, int count, int length, int step, int skip, int radius)
{
   unsigned divisor=2*radius+1;
   for (int row=0; row<count; row++, src+=skip, dst+=skip) {
      unsigned sum=0;
      for (int x=0; x<=radius; x++) sum+=src[MIN(x,length-1)*step];
      sum+=radius*src[0];
      for (int x=0; x<length; x++) {
         dst[x*step]=(sum+divisor/2)/divisor;
         sum+=src[MIN(x+radius+1,length-1)*step]-src[MAX(0,x-radius)*step];
      }
   }
}

/* Render the 2px-offset, 11px-blurred heading shadow in device pixels. */
void title_shadow(Scene *scene, cairo_t *cr, const char *string, const char *tag, Rect rect,
                  double size, double height, double tracking)
{
   const double pad=22, scale=scene->scale;
   int w=ceil((rect.w+2*pad)*scale), h=ceil((rect.h+2*pad)*scale);
   cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_A8,w,h);
   cairo_t *mask=cairo_create(surface);
   cairo_scale(mask,scale,scale);
   paragraph(scene,mask,string,tag,(Rect){pad,pad,rect.w,rect.h},size,height,TRUE,tracking,0xffffffff,TRUE);
   cairo_destroy(mask);
   cairo_surface_flush(surface);
   uint8_t *pixels=cairo_image_surface_get_data(surface);
   int stride=cairo_image_surface_get_stride(surface), radius=MAX(1,round(5*scale));
   g_autofree uint8_t *buffer=g_malloc_n(h,stride);
   for (int pass=0; pass<3; pass++) {
      blur_alpha(buffer,pixels,h,w,1,stride,radius);
      blur_alpha(pixels,buffer,w,h,stride,1,radius);
   }
   cairo_surface_mark_dirty(surface);
   cairo_save(cr);
   cairo_translate(cr,rect.x-pad,rect.y+2-pad);
   cairo_scale(cr,1/scale,1/scale);
   color(cr,0x03130dff);
   cairo_mask_surface(cr,surface,0,0);
   cairo_restore(cr);
   cairo_surface_destroy(surface);
}

/* Draw one pass of a clamped, sliding RGB average without allocating per pixel. */
static void blur_pass(uint32_t *dst, const uint32_t *src, int count, int length, int step, int skip, int radius)
{
   unsigned divisor=2*radius+1;
   for (int row=0; row<count; row++, src+=skip, dst+=skip) {
      unsigned r=0, g=0, b=0;
      for (int x=-radius; x<=radius; x++) {
         uint32_t px=src[CLAMP(x,0,length-1)*step];
         r+=(px >> 16)&255; g+=(px >> 8)&255; b+=px&255;
      }
      for (int x=0; x<length; x++) {
         dst[x*step]=(r/divisor << 16) | (g/divisor << 8) | (b/divisor);
         uint32_t next=src[MIN(x+radius+1,length-1)*step], old=src[MAX(0,x-radius)*step];
         r+=((next >> 16)&255)-((old >> 16)&255);
         g+=((next >> 8)&255)-((old >> 8)&255);
         b+=(next&255)-(old&255);
      }
   }
}

/* Cache the covered wallpaper, the two CSS gradients and the blurred backdrop. */
void render_background(Scene *scene, int width, int height)
{
   if (scene->background) cairo_surface_destroy(scene->background);
   if (scene->blurred) cairo_surface_destroy(scene->blurred);
   scene->background=cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
   cairo_t *cr=cairo_create(scene->background);
   double w=gdk_pixbuf_get_width(scene->wallpaper), h=gdk_pixbuf_get_height(scene->wallpaper);
   double cover=MAX(width/w, height/h);
   cairo_save(cr);
   cairo_translate(cr, (width-w*cover)/2, (height-h*cover)/2);
   cairo_scale(cr, cover, cover);
   gdk_cairo_set_source_pixbuf(cr, scene->wallpaper, 0, 0);
   cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
   cairo_paint(cr);
   cairo_restore(cr);

   cairo_pattern_t *gradient=cairo_pattern_create_linear(0,height,0,0);
   cairo_pattern_add_color_stop_rgba(gradient,0,5/255.,29/255.,19/255.,176/255.);
   cairo_pattern_add_color_stop_rgba(gradient,.53,5/255.,28/255.,19/255.,0);
   cairo_pattern_add_color_stop_rgba(gradient,1,5/255.,27/255.,19/255.,85/255.);
   cairo_set_source(cr, gradient);
   cairo_paint(cr);
   cairo_pattern_destroy(gradient);
   double dx=sin(112*G_PI/180), dy=-cos(112*G_PI/180);
   double half=(dx*width+dy*height)/2;
   gradient=cairo_pattern_create_linear(width/2.-dx*half,height/2.-dy*half,width/2.+dx*half,height/2.+dy*half);
   cairo_pattern_add_color_stop_rgba(gradient,0,6/255.,28/255.,21/255.,186/255.);
   cairo_pattern_add_color_stop_rgba(gradient,.56,9/255.,45/255.,37/255.,115/255.);
   cairo_pattern_add_color_stop_rgba(gradient,1,7/255.,40/255.,31/255.,130/255.);
   cairo_set_source(cr, gradient);
   cairo_paint(cr);
   cairo_pattern_destroy(gradient);
   cairo_destroy(cr);

   int bw=(width+3)/4, bh=(height+3)/4;
   scene->blurred=cairo_image_surface_create(CAIRO_FORMAT_RGB24,bw,bh);
   cr=cairo_create(scene->blurred);
   cairo_scale(cr, (double)bw/width, (double)bh/height);
   cairo_set_source_surface(cr, scene->background, 0, 0);
   cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
   cairo_paint(cr);
   cairo_destroy(cr);
   cairo_surface_flush(scene->blurred);
   uint32_t *pixels=(uint32_t *)cairo_image_surface_get_data(scene->blurred);
   int pitch=cairo_image_surface_get_stride(scene->blurred)/sizeof(*pixels);
   g_autofree uint32_t *buffer=g_new(uint32_t,(size_t)pitch*bh);
   int radius=MAX(1, (int)round(18.5*scene->scale/4-.5));
   for (int pass=0; pass<3; pass++) {
      blur_pass(buffer,pixels,bh,bw,1,pitch,radius);
      blur_pass(pixels,buffer,bw,bh,pitch,1,radius);
   }
   cairo_surface_mark_dirty(scene->blurred);
}

/* Blur only what is behind the panel and keep its overlay translucent. */
void glass(Scene *scene, cairo_t *cr, Rect rect, double radius, uint32_t fill, uint32_t border)
{
   cairo_save(cr);
   rounded(cr, snap(rect,scene->scale), radius);
   cairo_clip(cr);
   cairo_identity_matrix(cr);
   cairo_scale(cr, (double)cairo_image_surface_get_width(scene->background)/cairo_image_surface_get_width(scene->blurred),
                  (double)cairo_image_surface_get_height(scene->background)/cairo_image_surface_get_height(scene->blurred));
   cairo_set_source_surface(cr, scene->blurred, 0, 0);
   cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
   cairo_paint(cr);
   cairo_restore(cr);
   frame(cr, rect, radius, fill, border, scene->scale);
}
