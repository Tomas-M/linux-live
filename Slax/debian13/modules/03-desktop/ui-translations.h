#ifndef SLAX_UI_TRANSLATIONS_H
#define SLAX_UI_TRANSLATIONS_H

#include <glib/gi18n.h>
#include <locale.h>

#ifndef SLAX_LOCALEDIR
#define SLAX_LOCALEDIR "/usr/share/locale"
#endif

/* Bind the standalone application's catalog after adopting the session locale. */
static inline void slax_ui_translations(const char *domain)
{
    setlocale(LC_ALL,"");
    bindtextdomain(domain,SLAX_LOCALEDIR);
    bind_textdomain_codeset(domain,"UTF-8");
    textdomain(domain);
}

#endif
