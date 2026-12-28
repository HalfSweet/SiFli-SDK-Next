#include "components/boards/sf32lb57-lcd/expander.h"
#include "components/runtime/mutex.h"

/* I2C locks each transfer. One additional lock keeps read-modify-verify
 * sequences atomic across all board clients on this chip. */
static sf_mutex_t lock;
static sf_i2c_bus_handle_t shared_bus;
static uint8_t reserved[2];
enum { WAIT_MS = 50 };

sf_err_t sf32lb57_lcd_expander_open(sf32lb57_lcd_expander_t *client, sf_i2c_bus_handle_t bus,
                                    sf_aw9523_port_t port, uint8_t mask)
{
    if (!client || !bus || !mask || (port != SF_AW9523_PORT0 && port != SF_AW9523_PORT1)) {
        return SF_ERR_INVALID_ARG;
    }
    if (client->mask || (reserved[port] & mask) || (shared_bus && shared_bus != bus)) {
        return SF_ERR_BUSY;
    }
    if (!shared_bus && !sf_mutex_init(&lock)) {
        return SF_ERR_NO_MEM;
    }
    sf_aw9523_t chip = {.device = {.bus = bus, .address = 0x59}};
    sf_err_t status = SF_ERR_TIMEOUT;
    if (sf_mutex_take(&lock, WAIT_MS)) {
        status = sf_aw9523_probe(&chip, port) ? SF_OK : SF_ERR_IO;
        sf_mutex_give(&lock);
    }
    if (status != SF_OK) {
        if (!shared_bus) {
            sf_mutex_deinit(&lock);
        }
        return status;
    }
    reserved[port] |= mask;
    shared_bus = bus;
    *client = (sf32lb57_lcd_expander_t){.chip = chip, .mask = mask};
    return SF_OK;
}

static sf_err_t take_pin(sf32lb57_lcd_expander_t *client, uint8_t bit)
{
    if (!client || !bit || (bit & (bit - 1u))) {
        return SF_ERR_INVALID_ARG;
    }
    if (!(client->mask & bit)) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sf_mutex_take(&lock, WAIT_MS)) {
        return SF_ERR_TIMEOUT;
    }
    if (client->fault) {
        sf_mutex_give(&lock);
        return SF_ERR_INVALID_STATE;
    }
    return SF_OK;
}

sf_err_t sf32lb57_lcd_expander_write(sf32lb57_lcd_expander_t *client, uint8_t bit, bool high)
{
    sf_err_t err = take_pin(client, bit);
    if (err != SF_OK) {
        return err;
    }
    if (!(client->chip.claimed & bit)) {
        if (!sf_aw9523_open(&client->chip, bit, high)) {
            client->fault = true;
            err = SF_ERR_IO;
        }
    } else if (!sf_aw9523_write(&client->chip, bit, high)) {
        err = SF_ERR_IO;
    }
    sf_mutex_give(&lock);
    return err;
}

sf_err_t sf32lb57_lcd_expander_read(sf32lb57_lcd_expander_t *client, uint8_t bit, bool *high)
{
    if (!high) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = take_pin(client, bit);
    if (err != SF_OK) {
        return err;
    }
    if (!(client->chip.claimed & bit)) {
        err = SF_ERR_INVALID_STATE;
    } else if (!sf_aw9523_read(&client->chip, bit, high)) {
        err = SF_ERR_IO;
    }
    sf_mutex_give(&lock);
    return err;
}

sf_err_t sf32lb57_lcd_expander_close(sf32lb57_lcd_expander_t *client)
{
    if (!client || !client->mask) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sf_mutex_take(&lock, WAIT_MS)) {
        return SF_ERR_TIMEOUT;
    }
    client->fault = true;
    bool restored = sf_aw9523_restore(&client->chip);
    sf_mutex_give(&lock);
    if (!restored) {
        return SF_ERR_IO;
    }
    reserved[client->chip.port] &= ~client->mask;
    *client = (sf32lb57_lcd_expander_t){0};
    if (!reserved[0] && !reserved[1]) {
        shared_bus = NULL;
        sf_mutex_deinit(&lock);
    }
    return SF_OK;
}
