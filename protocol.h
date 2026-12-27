/* protocol.h - binary IPC protocol for the Longhorn 4011 style compositor.
 *
 * Modeled on the DCE.DLL <-> UXDESK window datagrams carried over \\UxSysPort:
 *   create 0x08, destroy 0x09, update 0x0A, z-order 0x0B, show 0x0C.
 * User-mode stand-ins (blueprint 3.1 / 3.5):
 *   control  : named pipe  \\\\.\\pipe\\LonghornCompositor  (message mode, duplex)
 *   pixels   : named section Local\\LH_Surf_<id>  (BGRA32, stride = width * 4, top-down)
 *
 * Fixed 64-byte little-endian messages, identical layout in both directions.
 * Every request is answered by one LhMsg reply: opcode echoed, flags = LH_OK or LH_ERR_*.
 */
#ifndef LH_PROTOCOL_H
#define LH_PROTOCOL_H

#include <stdint.h>

#define LH_PIPE_NAME        "\\\\.\\pipe\\LonghornCompositor"
#define LH_SURF_PREFIX      "Local\\LH_Surf_"

/* Opcodes: 0x08..0x0C are the verified DCE datagram codes */
#define LH_OP_CREATE        0x08u
#define LH_OP_DESTROY       0x09u
#define LH_OP_UPDATE        0x0Au
#define LH_OP_ZORDER        0x0Bu
#define LH_OP_SHOW          0x0Cu
/* compositor extensions */
#define LH_OP_SET_ALPHA     0x0Du
#define LH_OP_PING          0x0Eu

/* LH_OP_UPDATE flags (DCE update flags) */
#define LH_UPD_POSITION     0x01u   /* bit 0: left/top changed */
#define LH_UPD_DIRTY        0x02u   /* bit 1: dirty rect (right/bottom = dirty size, reserved) */
#define LH_UPD_REFRESH      0x10u   /* bit 4: refresh source pixels */

/* LH_OP_SHOW flags */
#define LH_SHOW_HIDE        0u
#define LH_SHOW_SHOW        1u

/* Reply status (reply.flags) */
#define LH_OK               0u
#define LH_ERR_BAD_OPCODE   1u
#define LH_ERR_NO_SURFACE   2u
#define LH_ERR_BAD_SIZE     3u
#define LH_ERR_NO_SPRITE    4u
#define LH_ERR_FULL         5u

#define LH_MAX_SURF_DIM     4096u
#define LH_MSG_SIZE         64u

#pragma pack(push, 1)
typedef struct LhMsg {
    uint32_t opcode;     /* +0x00 */
    uint32_t id;         /* +0x04  client surface id (client uses its PID); section = LH_SURF_PREFIX + decimal id */
    int32_t  left;       /* +0x08  window frame left (CREATE/UPDATE) */
    int32_t  top;        /* +0x0C  window frame top */
    int32_t  right;      /* +0x10  reserved (DCE rect right) */
    int32_t  bottom;     /* +0x14  reserved (DCE rect bottom) */
    uint32_t flags;      /* +0x18  update/show flags; reply: status */
    int32_t  z;          /* +0x1C  z-order (higher = nearer) */
    uint32_t alpha;      /* +0x20  0..255 opacity */
    uint32_t width;      /* +0x24  client surface width  (CREATE) */
    uint32_t height;     /* +0x28  client surface height (CREATE) */
    char     title[20];  /* +0x2C  caption, NUL padded */
} LhMsg;                 /* 0x40 = 64 bytes */
#pragma pack(pop)

typedef char lh_msg_size_check[(sizeof(LhMsg) == LH_MSG_SIZE) ? 1 : -1];

#endif
