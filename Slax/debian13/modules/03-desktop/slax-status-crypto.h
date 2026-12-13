/* A password must fit DynFileFS's byte limit and be enterable at the boot prompt. */
static gboolean valid_password(const char *text)
{
    if (!*text || strlen(text)>1024) return FALSE;
    for (const char *p=text;*p;p=g_utf8_next_char(p))
        if (g_unichar_iscntrl(g_utf8_get_char(p))) return FALSE;
    return TRUE;
}

/* A progress reply replaces all three fields, including a cleared conversion error. */
static void copy_encryption(JsonObject *to, JsonObject *from)
{
    const char *fields[]={"encryption","conversionPercent","conversionError"};
    for (guint i=0;i<G_N_ELEMENTS(fields);i++)
    {
        JsonNode *value=from ? json_object_get_member(from,fields[i]) : NULL;
        if (value) json_object_set_member(to,fields[i],json_node_copy(value));
        else json_object_remove_member(to,fields[i]);
    }
}
