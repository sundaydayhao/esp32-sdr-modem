#include "ble_provision.h"
#include <stdatomic.h>
#include <string.h>
#include "device_auth.h"
#include "esp_heap_caps.h"
#include "esp_hosted.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "net_uplink.h"
#include "nimble/nimble_port.h"
#include "provision_codec.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

void ble_store_config_init(void); /* NimBLE has no header for it */

static const char *TAG = "ble-provision";
static uint8_t own_address_type;
static atomic_int passkey = -1;

/* 7d1a000N-5d52-4c5e-9a2b-53647250726f, little endian; also in BleProvisioner.java. */
#define UUID(n) BLE_UUID128_INIT(0x6f, 0x72, 0x50, 0x72, 0x64, 0x53, 0x2b, 0x9a, \
                                 0x5e, 0x4c, 0x52, 0x5d, (n), 0x00, 0x1a, 0x7d)
static const ble_uuid128_t service_uuid = UUID(1);
static const ble_uuid128_t network_uuid = UUID(2);
static const ble_uuid128_t status_uuid = UUID(3);

static int write_network(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn; (void)attr; (void)arg;
    uint8_t data[32 + 1 + 63];
    uint16_t len = 0;
    char ssid[33], password[64];
    if (OS_MBUF_PKTLEN(ctxt->om) > sizeof(data) ||
        ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), &len) != 0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    int result = 0;
    if (!provision_parse_network(data, len, ssid, password)) result = BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    else if (net_uplink_set(ssid, password) != ESP_OK) result = BLE_ATT_ERR_UNLIKELY;
    memset(data, 0, sizeof(data));
    memset(password, 0, sizeof(password));
    return result;
}

static int read_status(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn; (void)attr; (void)arg;
    device_auth_info_t auth;
    net_uplink_status_t net;
    if (!device_auth_get(&auth)) return BLE_ATT_ERR_UNLIKELY;
    net_uplink_get_status(&net);
    char text[80];
    const size_t len = provision_format_status(text, sizeof(text), net.connected, net.ip, auth.code, net.ssid);
    return os_mbuf_append(ctxt->om, text, len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &network_uuid.u,
                .access_cb = write_network,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
            },
            {
                .uuid = &status_uuid.u,
                .access_cb = read_status,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN,
            },
            {0},
        },
    },
    {0},
};

static void advertise(void);

static int on_gap(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) advertise();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        atomic_store(&passkey, -1);
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        atomic_store(&passkey, -1);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            atomic_store(&passkey, (int)io.passkey);
            if (ble_sm_inject_io(event->passkey.conn_handle, &io) != 0) atomic_store(&passkey, -1);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* The phone lost its bond: drop ours; pairing still needs the passkey. */
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0)
            ble_store_util_delete_peer(&desc.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    return 0;
}

static void advertise(void)
{
    /* The service UUID goes in the advertisement (phones filter on it), the
     * name in the scan response: together they exceed one 31-byte packet. */
    const struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &service_uuid,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    const char *name = ble_svc_gap_device_name();
    const size_t len = strlen(name);
    const struct ble_hs_adv_fields response = {
        .name = (const uint8_t *)name,
        .name_len = len < 29 ? len : 29,
        .name_is_complete = len <= 29,
    };
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        /* Bluetooth only assists Wi-Fi: advertise sparsely to leave it airtime. */
        .itvl_min = BLE_GAP_ADV_ITVL_MS(400),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(500),
    };
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&response);
    if (rc == 0) rc = ble_gap_adv_start(own_address_type, NULL, BLE_HS_FOREVER, &params, on_gap, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "advertising failed: %d", rc);
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(0, &own_address_type) == 0)
        advertise();
    else
        ESP_LOGW(TAG, "no Bluetooth address");
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    vTaskDeleteWithCaps(NULL);
}

int ble_provision_passkey(void)
{
    return atomic_load(&passkey);
}

esp_err_t ble_provision_start(const char *name)
{
    /* The radio is on the C6; NimBLE runs here and talks to it over ESP-Hosted. */
    if (esp_hosted_connect_to_slave() != ESP_OK) return ESP_FAIL;
    /* Older C6 firmware enables its controller itself and rejects these calls. */
    if (esp_hosted_bt_controller_init() != ESP_OK || esp_hosted_bt_controller_enable() != ESP_OK)
        ESP_LOGW(TAG, "C6 did not accept the Bluetooth enable request; update its firmware if pairing fails");
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) return err;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) != 0 || ble_gatts_add_svcs(services) != 0 ||
        ble_svc_gap_device_name_set(name) != 0)
        return ESP_FAIL;
    ble_store_config_init();
    /* Bonds are written to NVS from this task, so its stack must be in
     * DMA-capable internal RAM; nimble_port_freertos_init() cannot ask for that. */
    return xTaskCreatePinnedToCoreWithCaps(host_task, "nimble_host", 6144, NULL, configMAX_PRIORITIES - 4,
               NULL, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA) == pdPASS ?
        ESP_OK : ESP_ERR_NO_MEM;
}
