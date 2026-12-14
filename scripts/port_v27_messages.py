'''V27: use an independent message characteristic on the existing split link.'''
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError("V27 split anchor mismatch: "+a[:100])
    return s.replace(a,b,1)
def central_hook(s):
    s=once(s,'static int start_scanning(void);','''#include "../../corne_message_wire.h"
void corne_msg_found(struct bt_conn *conn,uint16_t handle);
bool corne_msg_known(struct bt_conn *conn);
void corne_msg_lost(struct bt_conn *conn);

static int start_scanning(void);''')
    s=once(s,'    if (slot->conn != NULL) {\n        bt_conn_unref(slot->conn);',
              '    if (slot->conn != NULL) {\n        if(index==0)corne_msg_lost(slot->conn);\n        bt_conn_unref(slot->conn);')
    s=once(s,'''        if (bt_uuid_cmp(chrc_uuid, BT_UUID_DECLARE_128(ZMK_SPLIT_BT_CHAR_POSITION_STATE_UUID)) ==
            0) {''','''        if (bt_uuid_cmp(chrc_uuid,CORNE_MSG_UUID_PTR)==0) {
            if(peripheral_slot_index_for_conn(conn)==0)corne_msg_found(conn,bt_gatt_attr_value_handle(attr));
        } else if (bt_uuid_cmp(chrc_uuid, BT_UUID_DECLARE_128(ZMK_SPLIT_BT_CHAR_POSITION_STATE_UUID)) ==
            0) {''')
    s=once(s,'    return subscribed ? BT_GATT_ITER_STOP : BT_GATT_ITER_CONTINUE;',
              '    return subscribed && corne_msg_known(conn) ? BT_GATT_ITER_STOP : BT_GATT_ITER_CONTINUE;')
    return s
def right_hook(s):
    s=once(s,'BT_GATT_SERVICE_DEFINE(\n    split_svc,','''#include "../../corne_message_wire.h"
ssize_t corne_message_receive(struct bt_conn *conn,const struct bt_gatt_attr *attr,
                              const void *buf,uint16_t len,uint16_t offset,uint8_t flags);
static void corne_message_ccc(const struct bt_gatt_attr *attr,uint16_t value){
    ARG_UNUSED(attr);ARG_UNUSED(value);
}

BT_GATT_SERVICE_DEFINE(
    split_svc,''')
    s=once(s,'''                           split_svc_get_selected_phys_layout, split_svc_select_phys_layout,
                           NULL), );''','''                           split_svc_get_selected_phys_layout, split_svc_select_phys_layout,
                           NULL),
    /* Append only: the old key/sensor characteristic indices stay intact. */
    BT_GATT_CHARACTERISTIC(CORNE_MSG_UUID_PTR,BT_GATT_CHRC_WRITE_WITHOUT_RESP|BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_WRITE_ENCRYPT,NULL,corne_message_receive,NULL),
    BT_GATT_CCC(corne_message_ccc,BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT), );

void corne_message_send_reply(struct bt_conn *conn,const uint8_t *response);
void corne_message_send_reply(struct bt_conn *conn,const uint8_t *response){
    /* The value immediately precedes the appended CCC. Target only the
     * connection which originated the request; never broadcast settings. */
    const struct bt_gatt_attr *attr=&split_svc.attrs[split_svc.attr_count-2];
    if(bt_gatt_is_subscribed(conn,attr,BT_GATT_CCC_NOTIFY))
        (void)bt_gatt_notify(conn,attr,response,20);
}''')
    return s
def extend_message_plan(base,role,edits):
    src=base/'zmk/app/src'
    p=src/'split/bluetooth'/('central.c' if role=='left' else 'service.c')
    old=edits[p].decode() if p in edits else p.read_text(encoding='utf-8')
    edits[p]=(central_hook(old) if role=='left' else right_hook(old)).encode()
    for name in ['message_wire.h','message_client.inc','message_server.inc']:
        target=src/('corne_'+name)
        if target in edits or target.exists():raise RuntimeError("V27 existing message file: "+str(target))
        edits[target]=(ROOT/'dya/v21/v22'/name).read_bytes()
