/* Host cryptography for pairing. Nonces and passkeys come from the HCPU TRNG. */
#include "components/rng/rng.h"
#include <tinycrypt/aes.h>
#include <tinycrypt/constants.h>
#include <zephyr/bluetooth/crypto.h>
#include <zephyr/sys/byteorder.h>

int bt_rand(void *buf, size_t len)
{
    /* Another task may own the generator for one request. */
    for (int i = 0; i < 10; ++i) {
        sf_err_t err = sf_rng_fill(buf, len);
        if (err != SF_ERR_BUSY) {
            return err == SF_OK ? 0 : -EIO;
        }
        vTaskDelay(1);
    }
    return -EBUSY;
}

int bt_encrypt_le(const uint8_t key[16], const uint8_t plaintext[16], uint8_t enc_data[16])
{
    struct tc_aes_key_sched_struct schedule;
    uint8_t block[16];
    sys_memcpy_swap(block, key, sizeof(block));
    if (tc_aes128_set_encrypt_key(&schedule, block) != TC_CRYPTO_SUCCESS) {
        return -EINVAL;
    }
    sys_memcpy_swap(block, plaintext, sizeof(block));
    if (tc_aes_encrypt(enc_data, block, &schedule) != TC_CRYPTO_SUCCESS) {
        return -EINVAL;
    }
    sys_mem_swap(enc_data, sizeof(block));
    return 0;
}
