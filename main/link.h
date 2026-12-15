#pragma once
#define PD_FW_VERSION "pdclick-0.1.0"

typedef enum { PAIR_OK, PAIR_REJECTED, PAIR_NETWORK } pair_result_t;

pair_result_t link_pair(void);   // trade g_cfg.code for g_cfg.token (POST /api/clickers/pair)
void link_run(void);             // the websocket to /ws/clicker, forever; returns only if the token was revoked
