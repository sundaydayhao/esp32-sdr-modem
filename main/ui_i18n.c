#include "ui_i18n.h"
#include <stdarg.h>
#include <stdbool.h>
#include <string.h>
#include "ui_strings.inc"
#define UI_STRING_COUNT (sizeof(ui_strings)/sizeof(ui_strings[0]))
#define UI_INDEX_SIZE 1024u
_Static_assert(UI_STRING_COUNT < UI_INDEX_SIZE / 2, "grow UI_INDEX_SIZE with the catalog");
/* Screens translate every string on each render; a linear strcmp walk over the
 * catalog in flash costs more than drawing some of those labels. */
static uint16_t ui_index[UI_INDEX_SIZE];
static unsigned ui_hash(const char *s)
{
    unsigned h=2166136261u;
    while(*s)h=(h^(unsigned char)*s++)*16777619u;
    return h;
}
const char *ui_tr(const char *text)
{
    if(!text)return "";
    static bool ready;
    if(!ready){
        for(size_t n=0;n<UI_STRING_COUNT;++n){
            unsigned slot=ui_hash(ui_strings[n][0]);
            while(ui_index[slot&(UI_INDEX_SIZE-1)])++slot;
            ui_index[slot&(UI_INDEX_SIZE-1)]=(uint16_t)(n+1);
        }
        ready=true;
    }
    for(unsigned slot=ui_hash(text);;++slot){
        unsigned n=ui_index[slot&(UI_INDEX_SIZE-1)];
        if(!n)return text;
        if(!strcmp(text,ui_strings[n-1][0]))return ui_strings[n-1][1];
    }
}
/* lv_label_set_text re-measures and invalidates even when the text is
 * unchanged; the 100 ms screen refresh would otherwise redraw every label. */
static void label_store(lv_obj_t *obj,const char *text)
{
    const char *old=lv_label_get_text(obj);
    if(!old||strcmp(old,text))lv_label_set_text(obj,text);
}
void ui_label_set_text(lv_obj_t *obj,const char *text){label_store(obj,ui_tr(text));}
void ui_label_set_text_fmt(lv_obj_t *obj,const char *format,...)
{
    /* Only called with the LVGL lock held, so one buffer suffices. */
    static char text[1024];
    va_list args;va_start(args,format);
    int n=lv_vsnprintf(text,sizeof(text),ui_tr(format),args);
    va_end(args);
    if(n>=0&&(size_t)n<sizeof(text))label_store(obj,text);
    else{va_start(args,format);lv_label_set_text_vfmt(obj,ui_tr(format),args);va_end(args);}
}
void ui_dropdown_set_options(lv_obj_t *obj,const char *options){lv_dropdown_set_options(obj,ui_tr(options));}
void ui_checkbox_set_text(lv_obj_t *obj,const char *text){lv_checkbox_set_text(obj,ui_tr(text));}
