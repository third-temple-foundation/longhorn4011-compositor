/* sidebardata_proto.h - WM_COPYDATA protocol modeled on Longhorn 4011 SHELL32.DLL ord #233 / SidebarData.exe */
#ifndef LH_SIDEBARDATA_PROTO_H
#define LH_SIDEBARDATA_PROTO_H

#include <stdint.h>
#include <wchar.h>

#define LH_COPYDATA_SIDEBAR 0x400u  /* Exact Build 4011 SHELL32!DataSourceMgrWClass dwData opcode */
#define LH_SIDEBARDATA_MAGIC 0x4C485344u /* 'LHSD' */
#define LH_SIDEBAR_MAX_FILES 6

typedef struct LhSidebarTelemetry {
    uint32_t magic;
    uint32_t cpu_pct;
    uint32_t ram_pct;
    uint32_t ram_used_mb;
    uint32_t ram_total_mb;
    uint32_t uptime_sec;
    uint32_t file_count;
    wchar_t  files[LH_SIDEBAR_MAX_FILES][40];
} LhSidebarTelemetry;

#endif
