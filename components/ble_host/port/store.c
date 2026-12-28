/* Persistent backend for the Host settings tree. Each record is one NVS entry
 * under its settings name, next to the application's own keys. */
#include "store.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/settings/settings.h>
#include "host/hci_core.h"
#include "host/settings.h"

/* "bt/keys/" and 13 address digits. More identities would add a suffix. */
BUILD_ASSERT(CONFIG_BT_ID_MAX == 1, "settings names must fit an NVS key");

struct value {
    const char *data;
    size_t size;
};

static sf_nvs_handle_t storage;
static int load_error;

static ssize_t read_value(void *context, void *data, size_t size)
{
    const struct value *value = context;
    size = MIN(size, value->size);
    memcpy(data, value->data, size);
    return size;
}

static int load(struct settings_store *store, const struct settings_load_arg *arg)
{
    (void)store;
    char name[SF_NVS_KEY_MAX + 1], data[4 * CONFIG_BT_SETTINGS_CCC_STORE_MAX];
    /* The Host loads one complete key this way on each connection. A write from
     * the application meanwhile can make a walk skip entries. */
    if (arg->cb) {
        size_t size = 0;
        if (sf_nvs_get(storage, arg->subtree, data, sizeof(data), &size) == SF_OK) {
            struct value value = {data, size};
            settings_call_set_handler(arg->subtree, size, read_value, &value, arg);
        }
        return 0;
    }
    uint32_t cursor = 0;
    for (;;) {
        size_t size = 0;
        sf_err_t err = sf_nvs_next(storage, &cursor, name, data, sizeof(data), &size);
        if (err == SF_ERR_NOT_FOUND) {
            return 0;
        }
        /* Only the application stores larger values. */
        if (err != SF_OK && err != SF_ERR_NO_MEM) {
            load_error = -EIO;
            return load_error;
        }
        if (err == SF_OK && !strncmp(name, "bt/", 3)) {
            struct value value = {data, size};
            settings_call_set_handler(name, size, read_value, &value, arg);
        }
    }
}

static int save(struct settings_store *store, const char *name, const char *data, size_t size)
{
    (void)store;
    if (size) {
        return sf_nvs_set(storage, name, data, size) == SF_OK ? 0 : -EIO;
    }
    sf_err_t err = sf_nvs_erase(storage, name);
    return err == SF_OK || err == SF_ERR_NOT_FOUND ? 0 : -EIO;
}

int settings_backend_init(void)
{
    static const struct settings_store_itf interface = {.csi_load = load, .csi_save = save};
    static struct settings_store store = {.cs_itf = &interface};
    settings_src_register(&store);
    settings_dst_register(&store);
    return 0;
}

int sf_host_store_open(sf_nvs_handle_t nvs)
{
    storage = nvs;
    return nvs ? 0 : -EINVAL;
}

/* The volatile controller configuration carries no per-device public address.
 * Bond to a random static identity created on first boot and kept in storage. */
int sf_host_store_load(void)
{
    size_t count = 0;
    settings_load_subtree("bt/id");
    if (load_error) {
        return load_error;
    }
    bt_id_get(NULL, &count);
    if (!count) {
        int id = bt_id_create(NULL, NULL);
        if (id < 0) {
            return id;
        }
        atomic_set_bit(bt_dev.flags, BT_DEV_STORE_ID);
    }
    int err = settings_load();
    return load_error ? load_error : err;
}
