/*
 * NelfePlay "netplay a chaud" (live netplay) for libretro cores that speak the
 * Netpacket interface (RETRO_ENVIRONMENT_SET_NETPACKET_INTERFACE).
 *
 * Plain C99 + C11 atomics, no dependency on any game engine. A core calls
 * npl_register() ONCE in retro_load_game, ALWAYS (solo included): RetroArch only
 * accepts the interface at load time, and once it is registered RetroArch can
 * host (CMD_EVENT_NETPLAY_ENABLE_HOST) or join (CMD_EVENT_NETPLAY_INIT_DIRECT)
 * a session at any moment WITHOUT reloading the content. While no session runs
 * nothing changes for the game.
 *
 * The game binds its own Netpacket callbacks (npl_bind) whenever it wants to
 * take part; the module keeps the session state (off, host, client), the peers,
 * a small event queue (started, stopped, peer joined, peer left) and writes a
 * status file for the launcher (npl_write_status, contract in docs/NELFEPLAY.md).
 *
 * Threads: every libretro callback runs on the frontend thread; the getters,
 * npl_next_event() and npl_write_status() may be called from any thread.
 * npl_send() must be called on the frontend thread (libretro rule).
 */
#ifndef NELFEPLAY_NETPLAY_LIVE_H
#define NELFEPLAY_NETPLAY_LIVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NPL_VERSION 1
#define NPL_MAX_PEERS 16

enum npl_role {
	NPL_ROLE_OFF = 0,
	NPL_ROLE_HOST = 1,
	NPL_ROLE_CLIENT = 2
};

enum npl_event_type {
	NPL_EVENT_NONE = 0,
	NPL_EVENT_STARTED = 1,     /* a session started (role and client id in the getters) */
	NPL_EVENT_STOPPED = 2,     /* the session ended (host gone, disconnect, RetroArch toggled it off) */
	NPL_EVENT_PEER_JOINED = 3, /* host only: a client connected (client_id) */
	NPL_EVENT_PEER_LEFT = 4    /* host only: a client left (client_id) */
};

struct npl_event {
	int type;
	uint16_t client_id;
	uint32_t session; /* number of the session the event belongs to (1, 2...) */
};

/* The game's own Netpacket callbacks. All optional. They are called on the
 * frontend thread, after the module has updated its state. */
struct npl_game_callbacks {
	retro_netpacket_start_t start;
	retro_netpacket_receive_t receive;
	retro_netpacket_stop_t stop;
	retro_netpacket_poll_t poll;
	retro_netpacket_connected_t connected; /* NULL: every peer is accepted (up to NPL_MAX_PEERS) */
	retro_netpacket_disconnected_t disconnected;
};

/* Registers the module's Netpacket interface (call it in retro_load_game, for every
 * mode). protocol_version is the core's wire protocol (RetroArch refuses peers with
 * another one). game may be NULL and bound later. Returns false if the frontend has
 * no Netpacket interface (RetroArch older than 1.17): solo still works. */
bool npl_register(retro_environment_t environment, const char *protocol_version,
    const struct npl_game_callbacks *game);
/* Binds (or unbinds with NULL) the game's callbacks. A session already running is
 * announced to a newly bound game (its start callback is called on the next
 * frontend callback, on the frontend thread). */
void npl_bind(const struct npl_game_callbacks *game);
bool npl_registered(void);

int npl_role(void);
uint16_t npl_client_id(void);  /* 0 for the host, the frontend's id for a client */
uint32_t npl_session(void);    /* counts the sessions since the load (0: none yet) */
unsigned npl_peer_count(void); /* host: connected clients; client: 1 (the host) */
size_t npl_peers(uint16_t *out, size_t max);
bool npl_next_event(struct npl_event *out);

/* Frontend thread only: send through the running session. False when none. */
bool npl_send(int flags, const void *buf, size_t len, uint16_t client_id);

/* Free text the game sets to tell the launcher where it stands
 * ("solo", "waiting", "lobby", "group", "returning"...), 31 bytes at most. */
void npl_set_phase(const char *phase);
/* Free text of the game (ids, error), 191 bytes at most, written as "detail". */
void npl_set_detail(const char *detail);

/* Writes the status JSON atomically (UTF-8 path) when it changed or every
 * refresh_ms. Never on the frontend thread (file I/O). Returns true if written. */
bool npl_write_status(const char *path, uint64_t now_ms, uint32_t refresh_ms);

#ifdef __cplusplus
}
#endif

#endif /* NELFEPLAY_NETPLAY_LIVE_H */
