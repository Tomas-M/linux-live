/* Keep the Places catalog independent of the toolkit or file manager's domain. */
static const char *slax_places_text(const char *text)
{
    return text && *text ? g_dgettext("slax-places",text) : text;
}

/* Use the same filesystem root label in both sidebars. */
static inline const char *slax_places_root(void)
{
    return slax_places_text("File System (/)");
}

/* Share escaped device details between the file manager and native GTK choosers. */
static inline char *slax_places_detail(GVariant *location,const char *operation)
{
    const char *id,*name,*group,*icon,*type,*source,*path,*target,*reason;
    g_variant_get(location,"(&s&s&s&s&s&s&s&s&s)",&id,&name,&group,&icon,&type,&source,&path,&target,&reason);
    if (!operation && !strcmp(reason,"Needs filesystem check")) return g_strdup(slax_places_text("Check required"));
    const char *state=*path?slax_places_text("Mounted"):slax_places_text("Not mounted");
    if (*reason && strcmp(reason,"In use by Slax; cannot unmount")) state=slax_places_text(reason);
    if (operation)
    {
        if (!strcmp(reason,"Needs filesystem check")) state=slax_places_text("Checking…");
        else state=!strcmp(operation,"mount")?slax_places_text("Mounting…"):slax_places_text("Unmounting…");
    }
    char *origin=g_strdup(source);
    if (g_str_has_prefix(id,"block:")) { g_free(origin); origin=g_path_get_basename(source); }
    if (!strcmp(type,"vboxsf")) { g_free(origin); origin=g_strdup("VirtualBox"); }
    if (!strcmp(type,"fuse.vmhgfs-fuse")) { g_free(origin); origin=g_strdup("VMware"); }
    char *detail=g_markup_printf_escaped("%s · %s",state,origin);
    g_free(origin);
    return detail;
}
