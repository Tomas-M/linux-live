#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <unistd.h>

#define CONNMAN "net.connman"
#define POLICY_FILE "/etc/chromium/policies/managed/slax-connman-proxy.json"

static guint refresh_source;
static guint notify_source;
static char *published;

/* Translate ConnMan's generic or protocol-specific server URIs. */
static char *proxy_servers(GVariant *proxy)
{
   g_autoptr(GVariant) servers = g_variant_lookup_value(proxy, "Servers", G_VARIANT_TYPE_STRING_ARRAY);
   if (!servers) return NULL;

   g_autoptr(GString) rules = g_string_new(NULL);
   GVariantIter entries;
   const char *entry;
   g_variant_iter_init(&entries, servers);
   while (g_variant_iter_next(&entries, "&s", &entry)) {
      gboolean generic = strstr(entry, "://") == NULL;
      g_autofree char *address = generic ? g_strconcat("http://", entry, NULL) : g_strdup(entry);
      g_autoptr(GUri) uri = g_uri_parse(address, G_URI_FLAGS_NONE, NULL);
      if (!uri) continue;

      const char *host = g_uri_get_host(uri);
      int port = g_uri_get_port(uri);
      if (!host || !*host || strpbrk(host, ",;= \t\r\n") || port == 0) continue;

      const char *scheme = g_uri_get_scheme(uri);
      gboolean socks = g_str_equal(scheme, "socks4") || g_str_equal(scheme, "socks5");
      if (!socks && !g_str_equal(scheme, "http") && !g_str_equal(scheme, "https")) continue;

      /* Chromium handles proxy authentication itself. Omit URI credentials. */
      g_autofree char *server = g_uri_join(G_URI_FLAGS_NONE, scheme, NULL, host, port, "", NULL, NULL);
      if (generic) return g_steal_pointer(&server);
      g_string_append_printf(rules, "%s%s=%s", rules->len ? ";" : "", socks ? "socks" : scheme, server);
   }
   return rules->len ? g_strdup(rules->str) : NULL;
}

/* Preserve ConnMan's host exclusions and Chromium's implicit loopback bypass. */
static char *proxy_bypass_list(GVariant *proxy)
{
   g_autoptr(GVariant) excludes = g_variant_lookup_value(proxy, "Excludes", G_VARIANT_TYPE_STRING_ARRAY);
   if (!excludes) return NULL;

   g_autoptr(GString) rules = g_string_new(NULL);
   GVariantIter entries;
   const char *entry;
   g_variant_iter_init(&entries, excludes);
   while (g_variant_iter_next(&entries, "&s", &entry)) {
      if (*entry && !strpbrk(entry, ",;<>@ \t\r\n"))
         g_string_append_printf(rules, "%s%s", rules->len ? "," : "", entry);
   }
   return rules->len ? g_strdup(rules->str) : NULL;
}

/* Convert the default connected service's effective proxy into a Chromium policy. */
static char *proxy_policy(GVariant *service)
{
   const char *state = "";
   g_variant_lookup(service, "State", "&s", &state);
   if (!g_str_equal(state, "ready") && !g_str_equal(state, "online")) return NULL;

   g_autoptr(GVariant) proxy = g_variant_lookup_value(service, "Proxy", G_VARIANT_TYPE_VARDICT);
   g_autoptr(GVariant) config = g_variant_lookup_value(service, "Proxy.Configuration", G_VARIANT_TYPE_VARDICT);
   const char *method = "", *configured = "", *url = "";
   if (proxy) g_variant_lookup(proxy, "Method", "&s", &method);
   if (config) g_variant_lookup(config, "Method", "&s", &configured);

   const char *mode;
   g_autofree char *servers = NULL, *bypass = NULL, *pac = NULL;
   if (g_str_equal(configured, "direct")) {
      mode = "direct";
   } else if (g_str_equal(method, "manual")) {
      servers = proxy_servers(proxy);
      if (!servers) return NULL;
      bypass = proxy_bypass_list(proxy);
      mode = "fixed_servers";
   } else if (g_str_equal(method, "auto") || g_str_equal(configured, "auto")) {
      if (proxy) g_variant_lookup(proxy, "URL", "&s", &url);
      if (!*url && config) g_variant_lookup(config, "URL", "&s", &url);
      mode = "auto_detect";
      if (*url) {
         g_autoptr(GUri) uri = g_uri_parse(url, G_URI_FLAGS_ENCODED, NULL);
         if (!uri) return NULL;
         pac = g_uri_to_string_partial(uri, G_URI_HIDE_USERINFO);
         mode = "pac_script";
      }
   } else {
      return NULL;
   }

   g_autoptr(JsonNode) root = json_node_new(JSON_NODE_OBJECT);
   json_node_take_object(root, json_object_new());
   JsonObject *settings = json_object_new();
   json_object_set_object_member(json_node_get_object(root), "ProxySettings", settings);
   json_object_set_string_member(settings, "ProxyMode", mode);
   if (servers) json_object_set_string_member(settings, "ProxyServer", servers);
   if (bypass) json_object_set_string_member(settings, "ProxyBypassList", bypass);
   if (pac) json_object_set_string_member(settings, "ProxyPacUrl", pac);
   return json_to_string(root, FALSE);
}

/* Atomically publish complete JSON and notify Chromium of the final file. */
static gboolean write_policy(const char *json)
{
   g_autoptr(GError) error = NULL;
   if (!g_file_set_contents_full(POLICY_FILE, json ? json : "{}", -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, &error)) {
      g_warning("Cannot write Chromium proxy policy: %s", error->message);
      return FALSE;
   }
   int fd = g_open(POLICY_FILE, O_WRONLY | O_CLOEXEC, 0);
   if (fd >= 0) close(fd);
   return TRUE;
}

/* Chromium can miss a policy replacement during startup. Publish the latest value again. */
static gboolean notify_chromium(gpointer data G_GNUC_UNUSED)
{
   notify_source = 0;
   write_policy(published);
   return G_SOURCE_REMOVE;
}

/* Publish a regular file atomically so Chromium always reads complete JSON. */
static gboolean publish_policy(const char *json)
{
   if (g_strcmp0(json, published) == 0) return TRUE;
   if (!write_policy(json)) return FALSE;
   if (notify_source) g_source_remove(notify_source);
   notify_source = g_timeout_add_seconds(6, notify_chromium, NULL);
   g_free(published);
   published = g_strdup(json);
   return TRUE;
}

/* Read ConnMan's ordered list so proxy changes and route changes use the same snapshot. */
static gboolean refresh_policy(gpointer data)
{
   GDBusConnection *bus = data;
   g_autoptr(GError) error = NULL;
   g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, CONNMAN, "/", CONNMAN ".Manager",
      "GetServices", NULL, G_VARIANT_TYPE("(a(oa{sv}))"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, NULL, &error);
   refresh_source = 0;

   g_autofree char *json = NULL;
   if (reply) {
      g_autoptr(GVariant) services = g_variant_get_child_value(reply, 0);
      /* ConnMan puts the default service first, if it has one. */
      if (g_variant_n_children(services)) {
         g_autoptr(GVariant) first = g_variant_get_child_value(services, 0);
         g_autoptr(GVariant) properties = g_variant_get_child_value(first, 1);
         json = proxy_policy(properties);
      }
   } else if (!g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) &&
              !g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)) {
      g_warning("Cannot read ConnMan services: %s", error->message);
      refresh_source = g_timeout_add_seconds(5, refresh_policy, bus);
      return G_SOURCE_REMOVE;
   }

   if (!publish_policy(json)) refresh_source = g_timeout_add_seconds(5, refresh_policy, bus);
   return G_SOURCE_REMOVE;
}

/* Coalesce related ConnMan signals before querying the new default. */
static void proxy_changed(GDBusConnection *bus, const char *sender G_GNUC_UNUSED,
   const char *path G_GNUC_UNUSED, const char *interface G_GNUC_UNUSED, const char *signal G_GNUC_UNUSED,
   GVariant *parameters G_GNUC_UNUSED, gpointer data G_GNUC_UNUSED)
{
   if (!refresh_source) refresh_source = g_idle_add(refresh_policy, bus);
}

/* Watch the system bus independently of desktop logins and Chromium's lifetime. */
int main(void)
{
   g_autoptr(GError) error = NULL;
   g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
   if (!bus) {
      g_printerr("Cannot connect to the system bus: %s\n", error->message);
      return 1;
   }

   g_dbus_connection_signal_subscribe(bus, CONNMAN, CONNMAN ".Manager", "ServicesChanged", "/", NULL,
      G_DBUS_SIGNAL_FLAGS_NONE, proxy_changed, NULL, NULL);
   const char *properties[] = {"State", "Proxy", "Proxy.Configuration"};
   for (guint i = 0; i < G_N_ELEMENTS(properties); ++i)
      g_dbus_connection_signal_subscribe(bus, CONNMAN, CONNMAN ".Service", "PropertyChanged", NULL,
         properties[i], G_DBUS_SIGNAL_FLAGS_NONE, proxy_changed, NULL, NULL);
   g_dbus_connection_signal_subscribe(bus, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
      "/org/freedesktop/DBus", CONNMAN, G_DBUS_SIGNAL_FLAGS_NONE, proxy_changed, NULL, NULL);

   refresh_source = g_idle_add(refresh_policy, bus);
   g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
   g_main_loop_run(loop);
   return 0;
}
