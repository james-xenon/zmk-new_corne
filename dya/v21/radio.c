/* SPDX-License-Identifier: MIT
 * Bounded, volatile host-link power control. No split/advertising changes,
 * no connection parameter renegotiation, no persistence or polling.
 */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/net/buf.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/ble.h>
#include "corne_v21.h"
int corne_v21_host_power(bool write,int32_t requested,int32_t *actual) {
#if IS_ENABLED(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
    if (write && (requested<0 || requested>CONFIG_BT_CTLR_TX_PWR_DBM)) return -ERANGE;
    unsigned profile=zmk_ble_active_profile_index();
    if (!zmk_ble_profile_is_connected(profile)) return -ENOTCONN;
    bt_addr_le_t *addr=zmk_ble_profile_address(profile);
    if (!addr) return -ENOTCONN;
    struct bt_conn *conn=bt_conn_lookup_addr_le(BT_ID_DEFAULT,addr);
    if (!conn) return -ENOTCONN;
    struct bt_conn_info info;
    uint16_t handle;
    int rc=bt_conn_get_info(conn,&info);
    if (!rc && info.role!=BT_CONN_ROLE_PERIPHERAL) rc=-EINVAL;
    if (!rc) rc=bt_hci_get_conn_handle(conn,&handle);
    if (rc) goto done;
    struct net_buf *cmd,*rsp=NULL;
    if (write) {
        cmd=bt_hci_cmd_create(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL,sizeof(struct bt_hci_cp_vs_write_tx_power_level));
        if (!cmd) {rc=-ENOMEM;goto done;}
        struct bt_hci_cp_vs_write_tx_power_level *cp=net_buf_add(cmd,sizeof(*cp));
        cp->handle_type=BT_HCI_VS_LL_HANDLE_TYPE_CONN;
        cp->handle=sys_cpu_to_le16(handle); cp->tx_power_level=(int8_t)requested;
        rc=bt_hci_cmd_send_sync(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL,cmd,&rsp);
        if (!rc) {
            if (rsp->len<sizeof(struct bt_hci_rp_vs_write_tx_power_level)) rc=-EIO;
            else *actual=((struct bt_hci_rp_vs_write_tx_power_level *)rsp->data)->selected_tx_power;
            net_buf_unref(rsp);
        }
    } else {
        cmd=bt_hci_cmd_create(BT_HCI_OP_VS_READ_TX_POWER_LEVEL,sizeof(struct bt_hci_cp_vs_read_tx_power_level));
        if (!cmd) {rc=-ENOMEM;goto done;}
        struct bt_hci_cp_vs_read_tx_power_level *cp=net_buf_add(cmd,sizeof(*cp));
        cp->handle_type=BT_HCI_VS_LL_HANDLE_TYPE_CONN; cp->handle=sys_cpu_to_le16(handle);
        rc=bt_hci_cmd_send_sync(BT_HCI_OP_VS_READ_TX_POWER_LEVEL,cmd,&rsp);
        if (!rc) {
            if (rsp->len<sizeof(struct bt_hci_rp_vs_read_tx_power_level)) rc=-EIO;
            else *actual=((struct bt_hci_rp_vs_read_tx_power_level *)rsp->data)->tx_power_level;
            net_buf_unref(rsp);
        }
    }
done:
    bt_conn_unref(conn); return rc;
#else
    (void)write;(void)requested;(void)actual;return -ENOTSUP;
#endif
}
