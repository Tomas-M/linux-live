#include "greeter.h"
#include <math.h>

#define PICKER_WIDTH 760
#define PANEL_WIDTH 450
#define TITLE_SIZE 48
#define TITLE_LINE (TITLE_SIZE*1.13)
#define TITLE_TRACKING (-.043*TITLE_SIZE)
#define ROLE_LINE (14*1.35)
#define ACCOUNT_NAME_LINE 1.2

/* Match the CSS bezier curves using elapsed time as the horizontal axis. */
double ease(double fraction, double x1, double y1, double x2, double y2)
{
   if (fraction<=0 || fraction>=1) return CLAMP(fraction,0,1);
   double low=0, high=1;
   for (int i=0; i<12; i++) {
      double t=(low+high)/2, u=1-t;
      if (3*u*u*t*x1+3*u*t*t*x2+t*t*t<fraction) low=t;
      else high=t;
   }
   double t=(low+high)/2, u=1-t;
   return 3*u*u*t*y1+3*u*t*t*y2+t*t*t;
}

/* Interpolate hover changes even when the pointer leaves partway through. */
double hover_value(Hover hover, gint64 now, int duration)
{
   if (!hover.start) return hover.hot;
   double progress=ease((now-hover.start)/(1000.*duration),.25,.1,.25,1);
   return hover.from+(hover.hot-hover.from)*progress;
}

/* Measure the language panel once at full width and keep its heading height fixed. */
static double measure_picker(Scene *s)
{
   double heading_h=TITLE_LINE;
   for (unsigned i=0; i<s->languages->len; i++) {
      Language *language=language_at(s,i);
      double h=paragraph(s,NULL,language->copy[PICKER],language->tag,(Rect){0,0,PICKER_WIDTH,0},
                         TITLE_SIZE,TITLE_LINE,TRUE,TITLE_TRACKING,0,TRUE);
      heading_h=MAX(heading_h,h);
   }
   s->language_title=(Rect){0,0,PICKER_WIDTH,heading_h};
   double quick_top=heading_h+24, quick_width=(PICKER_WIDTH-10)/3.;
   double extra_top=quick_top+2*72+5+10;
   double x=17, y=extra_top+17;
   for (unsigned i=0; i<s->languages->len; i++) {
      Language *language=language_at(s,i);
      if (language->shortcut) {
         int index=language->shortcut-1;
         language->control.box=(Rect){(index%3)*(quick_width+5),quick_top+(index/3)*77,quick_width,72};
         continue;
      }
      double w=line(s,NULL,language->name,language->tag,(Rect){0},14,FALSE,0,0,FALSE,FALSE)+14;
      if (x+w>PICKER_WIDTH-17) { x=17; y+=35; }
      language->control.box=(Rect){x,y,w,32};
      x+=w+6;
   }
   double height=y+32+17;
   s->extra=(Rect){0,extra_top,PICKER_WIDTH,height-extra_top};
   return height;
}

/* Overlay both account layouts in the same space to keep the panel fixed. */
static double measure_panel(Scene *s, Language *language, double inset)
{
   double inner=PANEL_WIDTH-2*inset;
   double heading_h=paragraph(s,NULL,language->copy[TITLE],language->tag,(Rect){0,0,inner,0},
                              32,32*1.13,TRUE,-.043*32,0,TRUE);
   s->identity=(Rect){(PANEL_WIDTH-82)/2.,inset,82,82};
   s->heading=(Rect){inset,inset+82+13,inner,heading_h};
   double y=s->heading.y+heading_h+23, top=y;
   for (int i=ROOT; i<=GUEST; i++) {
      s->role_height[i]=paragraph(s,NULL,language->copy[ROOT_DESCRIPTION+i],language->tag,
                                 (Rect){0,0,inner-80,0},14,ROLE_LINE,FALSE,0,0,FALSE);
      double h=MAX(74,14+s->quick_size*ACCOUNT_NAME_LINE+1+s->role_height[i]);
      s->buttons[i].box=(Rect){inset,y,inner,h};
      y+=h+14;
   }
   double other_w=line(s,NULL,language->copy[OTHER_ACCOUNT],language->tag,(Rect){0},14,FALSE,0,0,FALSE,FALSE)+14;
   s->buttons[OTHER].box=(Rect){(PANEL_WIDTH-other_w)/2,y+5,other_w,32};
   s->buttons[USERNAME].box=(Rect){inset,top,inner,60};
   s->buttons[PASSWORD].box=(Rect){inset,top+70,inner,60};
   s->buttons[EYE].box=(Rect){inset+inner-42,top+73,38,54};
   s->buttons[SIGN_IN].box=(Rect){inset,top+148,inner,46};
   s->buttons[BACK].box=(Rect){21,21,36,36};
   return y+37+inset;
}

/* Move a rectangle without disturbing its size. */
static void offset(Rect *rect, double x, double y)
{
   rect->x+=x;
   rect->y+=y;
}

/* Align each native input or button with its painted control. */
static void place_control(Scene *s, Control *control)
{
   Rect box=control->box;
   int x=round(box.x*s->scale), y=round(box.y*s->scale);
   int width=round((box.x+box.w)*s->scale)-x, height=round((box.y+box.h)*s->scale)-y;
   gtk_fixed_move(GTK_FIXED(s->controls),control->widget,s->monitor.x+x,s->monitor.y+y);
   gtk_widget_set_size_request(control->widget,MAX(1,width),MAX(1,height));
}

/* Scale the full layouts together on small monitors and preserve their line wraps. */
void arrange_scene(Scene *s)
{
   double width=s->monitor.width, height=s->monitor.height;
   double reference=MAX(1280,width), inset=1+MIN(32,.024*reference);
   s->quick_size=MIN(24,.0165*reference);
   double picker_h=measure_picker(s), body_h=picker_h;
   for (unsigned i=0; i<s->languages->len; i++) body_h=MAX(body_h,measure_panel(s,language_at(s,i),inset));
   double panel_h=measure_panel(s,language_at(s,s->language),inset);
   s->scale=MIN(1,MIN(.9*width/PICKER_WIDTH,height/(body_h+133)));
   width/=s->scale;
   height/=s->scale;
   double center=(height+53)/2;
   s->brand=(Rect){CLAMP(.038*reference,20,64),40,32,32};
   double x=(width-PANEL_WIDTH)/2, y=center-panel_h/2;
   s->panel=(Rect){x,y,PANEL_WIDTH,panel_h};
   s->feedback=(Rect){x+inset,y+panel_h-25,PANEL_WIDTH-2*inset,20};
   offset(&s->identity,x,y);
   offset(&s->heading,x,y);
   for (int i=ROOT; i<=BACK; i++) offset(&s->buttons[i].box,x,y);
   if (s->page==CREDENTIALS) {
      Rect submit=s->buttons[SIGN_IN].box;
      s->feedback.y=submit.y+submit.h+10;
   }
   x=(width-PICKER_WIDTH)/2;
   y=center-picker_h/2;
   offset(&s->language_title,x,y);
   offset(&s->extra,x,y);
   for (unsigned i=0; i<s->languages->len; i++) offset(&language_at(s,i)->control.box,x,y);

   Rect power={width-60,height-60,36,36};
   s->buttons[KEYBOARD].box=(Rect){power.x-32,power.y,32,36};
   s->buttons[POWER].box=power;
   const char *tag=language_at(s,s->language)->tag;
   double restart_w=line(s,NULL,copy(s,RESTART_LABEL),tag,(Rect){0},14,TRUE,0,0,FALSE,FALSE);
   double shutdown_w=line(s,NULL,copy(s,SHUT_DOWN_LABEL),tag,(Rect){0},14,TRUE,0,0,FALSE,FALSE);
   double menu_w=MAX(160,MAX(restart_w,shutdown_w)+52);
   s->menu=(Rect){power.x+power.w-menu_w,power.y-84,menu_w,76};
   s->buttons[RESTART].box=(Rect){s->menu.x+5,s->menu.y+5,s->menu.w-10,32};
   s->buttons[SHUT_DOWN].box=(Rect){s->menu.x+5,s->menu.y+39,s->menu.w-10,32};
   for (int i=0; i<CONTROL_COUNT; i++) place_control(s,&s->buttons[i]);
   for (unsigned i=0; i<s->languages->len; i++) place_control(s,&language_at(s,i)->control);
}

/* Use the GTK hover state for pointer feedback. */
static gboolean hot(Control control)
{
   return gtk_widget_get_state_flags(control.widget)&GTK_STATE_FLAG_PRELIGHT;
}

/* Skip drawing outside the damaged region, allowing for outlines or shadows. */
static gboolean intersects(Rect clip, Rect box, double pad)
{
   return clip.x<box.x+box.w+pad && clip.x+clip.w>box.x-pad &&
          clip.y<box.y+box.h+pad && clip.y+clip.h>box.y-pad;
}

/* Paint the mockup's keyboard focus ring outside the control. */
static void focus(Scene *s, cairo_t *cr, Control control, double radius)
{
   if (!gtk_widget_has_visible_focus(control.widget)) return;
   Rect r=control.box;
   for (int i=4; i<=5; i++) {
      double d=i/s->scale;
      frame(cr,(Rect){r.x-d,r.y-d,r.w+2*d,r.h+2*d},radius+d,0,PRIMARY,s->scale);
   }
}

/* Interpolate an sRGB border over the shorter CSS border-color transition. */
static uint32_t mix(uint32_t from, uint32_t to, double value)
{
   uint32_t result=0;
   for (int shift=0; shift<32; shift+=8) {
      double a=(from>>shift)&255, b=(to>>shift)&255;
      result|=(uint32_t)round(a+(b-a)*value)<<shift;
   }
   return result;
}

/* Animate the account name and arrow into the upper row to reveal its description. */
static void account(Scene *s, cairo_t *cr, int id, gint64 now)
{
   Control control=s->buttons[id];
   Rect b=control.box;
   double motion=hover_value(s->account_hover[id],now,220);
   double border_amount=hover_value(s->account_border[id],now,160);
   frame(cr,b,13,SURFACE,mix(LINE,MUTED,border_amount),s->scale);
   Rect badge={b.x+13,b.y+(b.h-42)/2,42,42};
   frame(cr,badge,11,0xa2d98b22,0,s->scale);
   symbol(s,cr,id==ROOT ? "#user-shield" : "#user",(Rect){badge.x+9.5,badge.y+9.5,23,23},0xc9eeaaff);
   const char *tag=language_at(s,s->language)->tag;
   double x=badge.x+54, arrow_x=b.x+b.w-30, copy_w=b.x+b.w-13-x;
   const char *description=copy(s,ROOT_DESCRIPTION+id);
   double h=s->role_height[id], name_h=s->quick_size*ACCOUNT_NAME_LINE;
   double y=b.y+(b.h-name_h-1-h)/2, shift=(1-motion)*(h+1)/2;
   line(s,cr,id==ROOT ? "root" : "guest","en",(Rect){x,y+shift,arrow_x-12-x,name_h},
        s->quick_size,TRUE,0,INK,FALSE,FALSE);
   symbol(s,cr,"#next",(Rect){arrow_x,y+shift+(name_h-17)/2,17,17},INK);
   if (motion>0) paragraph(s,cr,description,tag,(Rect){x,y+name_h+1+(1-motion)*3,copy_w,h},
                           14,ROLE_LINE,FALSE,0,(MUTED&~255u)|(unsigned)round(255*motion),FALSE);
   focus(s,cr,control,13);
}

/* Draw the entry frames, placeholders and form actions over the native entries. */
static void form(Scene *s, cairo_t *cr)
{
   const char *tag=language_at(s,s->language)->tag;
   for (int i=USERNAME; i<=PASSWORD; i++) {
      Control control=s->buttons[i];
      Rect b=control.box;
      frame(cr,b,9,FIELD,gtk_widget_has_focus(control.widget) ? 0xc4e7b075 : LINE,s->scale);
      if (!gtk_entry_get_text_length(GTK_ENTRY(control.widget))) {
         const char *placeholder=copy(s,i==USERNAME ? USER_LABEL : PASSWORD_LABEL);
         line(s,cr,placeholder,tag,(Rect){b.x+13,b.y,b.w-26,b.h},16,FALSE,0,MUTED,FALSE,FALSE);
      }
   }
   Control eye=s->buttons[EYE];
   if (hot(eye)) frame(cr,eye.box,6,SURFACE,0,s->scale);
   gboolean visible=gtk_entry_get_visibility(GTK_ENTRY(s->buttons[PASSWORD].widget));
   symbol(s,cr,visible ? "#eye-off" : "#eye",(Rect){eye.box.x+10,eye.box.y+18,18,18},hot(eye) ? INK : MUTED);
   focus(s,cr,eye,6);
   Control submit=s->buttons[SIGN_IN];
   Rect b=submit.box;
   frame(cr,b,10,hot(submit) ? 0xeafec5ff : PRIMARY,0,s->scale);
   const char *label=copy(s,SUBMIT_LABEL);
   double text_w=line(s,NULL,label,tag,(Rect){0},16,TRUE,0,0,FALSE,FALSE);
   double x=b.x+(b.w-text_w-25)/2;
   line(s,cr,label,tag,(Rect){x,b.y,text_w,b.h},16,TRUE,0,BUTTON_INK,FALSE,FALSE);
   symbol(s,cr,"#next",(Rect){x+text_w+9,b.y+(b.h-16)/2,16,16},BUTTON_INK);
   focus(s,cr,submit,10);
}

/* Draw a localized picker heading at its current opacity and vertical offset. */
static void picker_title(Scene *s, cairo_t *cr, unsigned index, double alpha, double dy)
{
   if (alpha<=0) return;
   Language *language=language_at(s,index);
   Rect title=s->language_title;
   title.y+=dy;
   cairo_push_group(cr);
   title_shadow(s,cr,language->copy[PICKER],language->tag,title,TITLE_SIZE,TITLE_LINE,TITLE_TRACKING);
   paragraph(s,cr,language->copy[PICKER],language->tag,title,TITLE_SIZE,TITLE_LINE,TRUE,TITLE_TRACKING,INK,TRUE);
   cairo_pop_group_to_source(cr);
   cairo_paint_with_alpha(cr,alpha);
}

/* Keep language choices stationary while the previous and next headings fade. */
static void languages(Scene *s, cairo_t *cr, gint64 now)
{
   shadow(cr,s->extra,14,16,35,0x0b1a136b);
   glass(s,cr,s->extra,14,0x102f25ed,0xc4e7b075);
   for (unsigned i=0; i<s->languages->len; i++) {
      Language *language=language_at(s,i);
      double alpha=hover_value(language->heading,now,160);
      picker_title(s,cr,i,alpha,4*(1-alpha));
      Control control=language->control;
      gboolean hover=hot(control) || s->activating==CONTROL_COUNT+(int)i;
      if (language->shortcut) {
         frame(cr,control.box,12,hover ? PRIMARY : 0x163a2fe8,hover ? PRIMARY_BORDER : 0xc3e3b865,s->scale);
         line(s,cr,language->name,language->tag,control.box,s->quick_size,TRUE,0,
              hover ? BUTTON_INK : 0xf1faebff,TRUE,FALSE);
         focus(s,cr,control,12);
      } else {
         line(s,cr,language->name,language->tag,control.box,14,FALSE,0,
              hover ? PRIMARY : 0xf1faebff,TRUE,hover);
         focus(s,cr,control,7);
      }
   }
}

/* Paint the avatar and title at the top of the account panel. */
static void identity(Scene *s, cairo_t *cr, Rect clip)
{
   Rect avatar=s->identity;
   if (intersects(clip,avatar,1/s->scale)) {
      double cx=avatar.x+avatar.w/2, cy=avatar.y+avatar.h/2;
      double gradient_y=avatar.y+avatar.h*.3;
      double radius=hypot(avatar.w/2,avatar.h*.7)*.78;
      cairo_pattern_t *gradient=cairo_pattern_create_radial(cx,gradient_y,0,cx,gradient_y,radius);
      cairo_pattern_add_color_stop_rgb(gradient,0,65/255.,99/255.,75/255.);
      cairo_pattern_add_color_stop_rgb(gradient,1,29/255.,56/255.,43/255.);
      cairo_save(cr);
      cairo_arc(cr,cx,cy,avatar.w/2,0,2*G_PI);
      cairo_clip(cr);
      cairo_set_source(cr,gradient);
      cairo_paint(cr);
      color(cr,0x102e2459);
      cairo_arc(cr,cx,cy,avatar.w/2-2,0,2*G_PI);
      cairo_set_line_width(cr,4);
      cairo_stroke(cr);
      cairo_restore(cr);
      cairo_pattern_destroy(gradient);
      frame(cr,avatar,avatar.w/2,0,0xcdebb966,s->scale);
      double size=(avatar.w-2)*.64;
      symbol(s,cr,"#user",(Rect){cx-size/2,cy-size/2,size,size},0xd9ebcbff);
   }
   if (intersects(clip,s->heading,4))
      paragraph(s,cr,copy(s,TITLE),language_at(s,s->language)->tag,s->heading,32,32*1.13,TRUE,-.043*32,INK,TRUE);
}

/* Paint only the affected parts of the login panel on a hover frame. */
static void login(Scene *s, cairo_t *cr, gint64 now, Rect clip)
{
   double pad=6/s->scale;
   Rect panel=s->panel;
   if (!intersects(clip,panel,116)) return;
   /* The opaque glass backdrop covers the shadow inside the panel's straight sides. */
   gboolean inside=clip.x>=panel.x+1 && clip.x+clip.w<=panel.x+panel.w-1 &&
                   clip.y>=panel.y+24 && clip.y+clip.h<=panel.y+panel.h-24;
   if (!inside) shadow(cr,panel,24,24,68,0x06120d60);
   glass(s,cr,panel,24,0x0b241cdb,0xecffe656);
   identity(s,cr,clip);
   Control back=s->buttons[BACK];
   Rect b=back.box;
   if (intersects(clip,b,pad)) {
      double back_alpha=s->activating==BACK ? 1 : hover_value(s->back_hover,now,160);
      symbol(s,cr,"#back",(Rect){b.x+8,b.y+8,20,20},mix(0xf4f9ef80,INK,back_alpha));
      focus(s,cr,back,7);
   }
   if (s->fading_panel) cairo_push_group(cr);
   Rect feedback=s->feedback;
   if (s->page==CREDENTIALS) form(s,cr);
   else {
      for (int i=ROOT; i<=GUEST; i++)
         if (intersects(clip,s->buttons[i].box,pad)) account(s,cr,i,now);
      Control other=s->buttons[OTHER];
      if (!gtk_widget_get_visible(other.widget)) {
         feedback.y=other.box.y;
         feedback.h=other.box.h;
      } else if (intersects(clip,other.box,pad)) {
         gboolean hover=hot(other) || s->activating==OTHER;
         line(s,cr,copy(s,OTHER_ACCOUNT),language_at(s,s->language)->tag,other.box,14,FALSE,0,hover ? PRIMARY : INK,TRUE,hover);
         focus(s,cr,other,4);
      }
   }
   if (s->status && intersects(clip,feedback,2))
      line(s,cr,s->status,NULL,feedback,13,FALSE,0,s->error ? 0xffc7b5ff : MUTED,TRUE,FALSE);
   if (s->fading_panel) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr,s->opacity);
   }
}

/* Use the power glyph itself for pointer and keyboard feedback. */
static void power_menu(Scene *s, cairo_t *cr)
{
   Control power=s->buttons[POWER];
   Rect b=power.box;
   gboolean active=hot(power) || gtk_widget_has_visible_focus(power.widget) || s->power;
   symbol(s,cr,"#power",(Rect){b.x+8,b.y+8,20,20},active ? INK : PRIMARY);
   if (!s->power) return;
   shadow(cr,s->menu,12,9,24,0x0b1a136b);
   glass(s,cr,s->menu,12,0x102f25ed,0xc4e7b075);
   const char *tag=language_at(s,s->language)->tag;
   for (int i=RESTART; i<=SHUT_DOWN; i++) {
      Control action=s->buttons[i];
      b=action.box;
      if (hot(action)) frame(cr,b,7,0x2a5239ff,0,s->scale);
      symbol(s,cr,i==RESTART ? "#restart" : "#power",(Rect){b.x+8,b.y+7,18,18},PRIMARY);
      line(s,cr,copy(s,i==RESTART ? RESTART_LABEL : SHUT_DOWN_LABEL),tag,
           (Rect){b.x+34,b.y,b.w-34,b.h},14,TRUE,0,INK,FALSE,FALSE);
      focus(s,cr,action,7);
   }
}

/* Fade foreground groups independently of the wallpaper, brand and power button. */
gboolean draw_scene(GtkWidget *widget, cairo_t *cr, Scene *s)
{
   (void)widget;
   if (s->blackout>=1) {
      cairo_set_source_rgb(cr,17/255.,17/255.,17/255.);
      cairo_paint(cr);
      return FALSE;
   }
   if (!s->background) return FALSE;
   gint64 now=g_get_monotonic_time();
   cairo_set_source_surface(cr,s->background,0,0);
   cairo_paint(cr);
   cairo_translate(cr,s->monitor.x,s->monitor.y);
   cairo_scale(cr,s->scale,s->scale);
   double x1,y1,x2,y2;
   cairo_clip_extents(cr,&x1,&y1,&x2,&y2);
   Rect clip={x1,y1,x2-x1,y2-y1};
   Rect logo={s->brand.x+40,s->brand.y+2,72,28};
   if (intersects(clip,s->brand,1)) image_in(cr,s->clover,s->brand,FALSE);
   if (intersects(clip,logo,1)) image_in(cr,s->wordmark,logo,TRUE);
   gboolean fade=!s->fading_panel && s->opacity<1;
   if (fade) cairo_push_group(cr);
   if (s->page==LANGUAGES) languages(s,cr,now);
   else login(s,cr,now,clip);
   if (fade) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr,s->opacity);
   }
   if (s->page==LANGUAGES && s->status) {
      Rect b=s->buttons[POWER].box;
      line(s,cr,s->status,NULL,(Rect){b.x-446,b.y,400,b.h},13,FALSE,0,s->error ? 0xffc7b5ff : MUTED,TRUE,FALSE);
   }
   if (intersects(clip,s->buttons[POWER].box,6/s->scale) || (s->power && intersects(clip,s->menu,42)))
      power_menu(s,cr);
   if (s->blackout>0) {
      cairo_set_source_rgba(cr,17/255.,17/255.,17/255.,s->blackout);
      cairo_paint(cr);
   }
   return FALSE;
}
