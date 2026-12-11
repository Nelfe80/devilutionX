/* NelfePlay "netplay a chaud" : see nelfeplay_netplay_live.h. */
#include "nelfeplay_netplay_live.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define NPL_EVENTS 64

static atomic_flag Lock = ATOMIC_FLAG_INIT;
static bool Registered;
static struct npl_game_callbacks Game;
static bool GameBound;
static bool AnnouncePending; /* a session was running when the game was bound */
static retro_netpacket_send_t SendFn;
static retro_netpacket_poll_receive_t PollReceiveFn;

static atomic_int Role;
static atomic_uint ClientId;
static atomic_uint Session;
static uint16_t Peers[NPL_MAX_PEERS];
static unsigned PeerCount;
static struct npl_event Events[NPL_EVENTS];
static unsigned EventHead, EventCount;
static char Phase[32] = "idle";
static char Detail[192];
static atomic_uint Revision; /* bumped by every change the status file shows */
static unsigned WrittenRevision = 0xFFFFFFFFu;
static uint64_t WrittenAt;

static void Acquire(void)
{
	while (atomic_flag_test_and_set_explicit(&Lock, memory_order_acquire)) {
	}
}

static void Release(void) { atomic_flag_clear_explicit(&Lock, memory_order_release); }

/* Lock held. */
static void PushEvent(int type, uint16_t client)
{
	struct npl_event *slot;
	if (EventCount == NPL_EVENTS) { /* full: the oldest is dropped */
		EventHead = (EventHead + 1) % NPL_EVENTS;
		--EventCount;
	}
	slot = &Events[(EventHead + EventCount) % NPL_EVENTS];
	slot->type = type;
	slot->client_id = client;
	slot->session = atomic_load(&Session);
	++EventCount;
	atomic_fetch_add(&Revision, 1);
}

static void RETRO_CALLCONV OnStart(uint16_t client_id, retro_netpacket_send_t send, retro_netpacket_poll_receive_t poll)
{
	struct npl_game_callbacks game;
	bool bound;
	Acquire();
	SendFn = send;
	PollReceiveFn = poll;
	PeerCount = 0;
	atomic_fetch_add(&Session, 1);
	atomic_store(&ClientId, client_id);
	atomic_store(&Role, client_id == 0 ? NPL_ROLE_HOST : NPL_ROLE_CLIENT);
	if (client_id != 0) {
		Peers[0] = 0; /* a client talks to the host only */
		PeerCount = 1;
	}
	PushEvent(NPL_EVENT_STARTED, client_id);
	AnnouncePending = false;
	game = Game;
	bound = GameBound;
	Release();
	if (bound && game.start != NULL) game.start(client_id, send, poll);
}

static void RETRO_CALLCONV OnReceive(const void *buf, size_t len, uint16_t client_id)
{
	retro_netpacket_receive_t receive;
	Acquire();
	receive = GameBound ? Game.receive : NULL;
	Release();
	if (receive != NULL) receive(buf, len, client_id);
}

static void RETRO_CALLCONV OnStop(void)
{
	retro_netpacket_stop_t stop;
	Acquire();
	SendFn = NULL;
	PollReceiveFn = NULL;
	PeerCount = 0;
	AnnouncePending = false;
	atomic_store(&Role, NPL_ROLE_OFF);
	PushEvent(NPL_EVENT_STOPPED, 0);
	stop = GameBound ? Game.stop : NULL;
	Release();
	if (stop != NULL) stop();
}

static void RETRO_CALLCONV OnPoll(void)
{
	struct npl_game_callbacks game;
	bool bound, announce;
	uint16_t peers[NPL_MAX_PEERS];
	unsigned count, i;
	uint16_t client;
	retro_netpacket_send_t send;
	retro_netpacket_poll_receive_t pollReceive;
	Acquire();
	game = Game;
	bound = GameBound;
	announce = bound && AnnouncePending && atomic_load(&Role) != NPL_ROLE_OFF;
	if (announce) AnnouncePending = false;
	count = PeerCount;
	memcpy(peers, Peers, sizeof(Peers));
	client = (uint16_t)atomic_load(&ClientId);
	send = SendFn;
	pollReceive = PollReceiveFn;
	Release();
	if (announce && game.start != NULL) {
		/* The game was bound during a running session: same order as RetroArch. */
		game.start(client, send, pollReceive);
		if (client == 0 && game.connected != NULL)
			for (i = 0; i < count; ++i) game.connected(peers[i]);
	}
	if (bound && game.poll != NULL) game.poll();
}

static bool RETRO_CALLCONV OnConnected(uint16_t client_id)
{
	retro_netpacket_connected_t connected;
	bool accept = true;
	unsigned i;
	Acquire();
	connected = GameBound ? Game.connected : NULL;
	Release();
	if (connected != NULL) accept = connected(client_id);
	Acquire();
	for (i = 0; i < PeerCount; ++i)
		if (Peers[i] == client_id) break;
	if (accept && i == PeerCount) {
		if (PeerCount < NPL_MAX_PEERS) {
			Peers[PeerCount++] = client_id;
			PushEvent(NPL_EVENT_PEER_JOINED, client_id);
		} else {
			accept = false;
		}
	}
	Release();
	return accept;
}

static void RETRO_CALLCONV OnDisconnected(uint16_t client_id)
{
	retro_netpacket_disconnected_t disconnected;
	unsigned i;
	Acquire();
	for (i = 0; i < PeerCount; ++i) {
		if (Peers[i] != client_id) continue;
		Peers[i] = Peers[--PeerCount];
		PushEvent(NPL_EVENT_PEER_LEFT, client_id);
		break;
	}
	disconnected = GameBound ? Game.disconnected : NULL;
	Release();
	if (disconnected != NULL) disconnected(client_id);
}

bool npl_register(retro_environment_t environment, const char *protocol_version,
    const struct npl_game_callbacks *game)
{
	static struct retro_netpacket_callback callbacks;
	npl_bind(game);
	if (environment == NULL) return false;
	callbacks.start = OnStart;
	callbacks.receive = OnReceive;
	callbacks.stop = OnStop;
	callbacks.poll = OnPoll;
	callbacks.connected = OnConnected;
	callbacks.disconnected = OnDisconnected;
	callbacks.protocol_version = protocol_version;
	Registered = environment(RETRO_ENVIRONMENT_SET_NETPACKET_INTERFACE, &callbacks);
	atomic_fetch_add(&Revision, 1);
	return Registered;
}

void npl_bind(const struct npl_game_callbacks *game)
{
	Acquire();
	if (game != NULL) {
		Game = *game;
		if (!GameBound && atomic_load(&Role) != NPL_ROLE_OFF) AnnouncePending = true;
		GameBound = true;
	} else {
		memset(&Game, 0, sizeof(Game));
		GameBound = false;
		AnnouncePending = false;
	}
	Release();
}

bool npl_registered(void) { return Registered; }
int npl_role(void) { return atomic_load(&Role); }
uint16_t npl_client_id(void) { return (uint16_t)atomic_load(&ClientId); }
uint32_t npl_session(void) { return atomic_load(&Session); }

unsigned npl_peer_count(void)
{
	unsigned count;
	Acquire();
	count = PeerCount;
	Release();
	return count;
}

size_t npl_peers(uint16_t *out, size_t max)
{
	size_t count;
	Acquire();
	count = PeerCount < max ? PeerCount : max;
	if (out != NULL && count > 0) memcpy(out, Peers, count * sizeof(uint16_t));
	Release();
	return count;
}

bool npl_next_event(struct npl_event *out)
{
	bool found = false;
	Acquire();
	if (EventCount > 0) {
		if (out != NULL) *out = Events[EventHead];
		EventHead = (EventHead + 1) % NPL_EVENTS;
		--EventCount;
		found = true;
	}
	Release();
	return found;
}

bool npl_send(int flags, const void *buf, size_t len, uint16_t client_id)
{
	retro_netpacket_send_t send;
	Acquire();
	send = SendFn;
	Release();
	if (send == NULL) return false;
	send(flags, buf, len, client_id);
	return true;
}

static void CopyText(char *target, size_t size, const char *text)
{
	size_t i = 0;
	if (text != NULL)
		for (; text[i] != '\0' && i + 1 < size; ++i)
			target[i] = (text[i] == '"' || text[i] == '\\' || (unsigned char)text[i] < 0x20) ? '_' : text[i];
	target[i] = '\0';
}

void npl_set_phase(const char *phase)
{
	Acquire();
	if (strncmp(Phase, phase != NULL ? phase : "", sizeof(Phase)) != 0) {
		CopyText(Phase, sizeof(Phase), phase);
		atomic_fetch_add(&Revision, 1);
	}
	Release();
}

void npl_set_detail(const char *detail)
{
	char clean[sizeof(Detail)];
	CopyText(clean, sizeof(clean), detail);
	Acquire();
	if (strcmp(Detail, clean) != 0) {
		memcpy(Detail, clean, sizeof(Detail));
		atomic_fetch_add(&Revision, 1);
	}
	Release();
}

static FILE *OpenUtf8(const char *path, const char *mode)
{
#ifdef _WIN32
	wchar_t wide[1024], wideMode[8];
	if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024) == 0) return NULL;
	if (MultiByteToWideChar(CP_UTF8, 0, mode, -1, wideMode, 8) == 0) return NULL;
	return _wfopen(wide, wideMode);
#else
	return fopen(path, mode);
#endif
}

static bool ReplaceUtf8(const char *from, const char *to)
{
#ifdef _WIN32
	wchar_t wideFrom[1024], wideTo[1024];
	int attempt;
	if (MultiByteToWideChar(CP_UTF8, 0, from, -1, wideFrom, 1024) == 0) return false;
	if (MultiByteToWideChar(CP_UTF8, 0, to, -1, wideTo, 1024) == 0) return false;
	for (attempt = 0; attempt < 20; ++attempt) { /* a reader may hold the file a moment */
		if (MoveFileExW(wideFrom, wideTo, MOVEFILE_REPLACE_EXISTING)) return true;
		Sleep(5);
	}
	return false;
#else
	return rename(from, to) == 0;
#endif
}

bool npl_write_status(const char *path, uint64_t now_ms, uint32_t refresh_ms)
{
	static const char *const Roles[] = { "off", "host", "client" };
	char json[1024], temporary[1100];
	uint16_t peers[NPL_MAX_PEERS];
	unsigned count, i, revision;
	int role, length;
	FILE *file;
	if (path == NULL || *path == '\0') return false;
	revision = atomic_load(&Revision);
	if (revision == WrittenRevision && now_ms - WrittenAt < refresh_ms) return false;
	Acquire();
	role = atomic_load(&Role);
	count = PeerCount;
	memcpy(peers, Peers, sizeof(Peers));
	length = snprintf(json, sizeof(json),
	    "{\"v\":%d,\"t\":%llu,\"registered\":%s,\"role\":\"%s\",\"client_id\":%u,\"session\":%u,\"phase\":\"%s\",\"detail\":\"%s\",\"peers\":[",
	    NPL_VERSION, (unsigned long long)now_ms, Registered ? "true" : "false", Roles[role >= 0 && role <= 2 ? role : 0],
	    atomic_load(&ClientId), atomic_load(&Session), Phase, Detail);
	Release();
	for (i = 0; i < count && length > 0 && (size_t)length < sizeof(json) - 16; ++i)
		length += snprintf(json + length, sizeof(json) - (size_t)length, i == 0 ? "%u" : ",%u", peers[i]);
	if (length <= 0 || (size_t)length >= sizeof(json) - 4) return false;
	memcpy(json + length, "]}\n", 4);
	length += 3;
	snprintf(temporary, sizeof(temporary), "%s.tmp", path);
	file = OpenUtf8(temporary, "wb");
	if (file == NULL) return false;
	if (fwrite(json, 1, (size_t)length, file) != (size_t)length) {
		fclose(file);
		return false;
	}
	fclose(file);
	if (!ReplaceUtf8(temporary, path)) return false;
	WrittenRevision = revision;
	WrittenAt = now_ms;
	return true;
}
