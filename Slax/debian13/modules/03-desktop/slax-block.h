/* Share opaque volume identities between Slax Places and saved-changes setup. */
#include <libudev.h>

/* A mount or label change leaves the hardware generation and filesystem intact. */
static char *block_identity(struct udev_device *device,const char *type,const char *uuid)
{
    struct udev_device *parent=udev_device_get_parent_with_subsystem_devtype(device,"block","disk");
    if (!parent) parent=device;
    const char *sequence=udev_device_get_sysattr_value(parent,"diskseq");
    return g_strdup_printf("%s:%s:%s:%s",udev_device_get_syspath(device),sequence?sequence:"",uuid?uuid:"",type);
}

/* Only the opaque ID crosses the mount helper's command line. */
static char *place_id(const char *kind,const char *identity)
{
    g_autofree char *hash=g_compute_checksum_for_string(G_CHECKSUM_SHA256,identity,-1);
    return g_strconcat(kind,":",hash,NULL);
}
