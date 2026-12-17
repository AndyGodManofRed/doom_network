/*
 * B04a test: Room side IPC adapter (d_room_ipc.c) with real records.
 * Records are built with B's ipc_encode and the public frame codec,
 * and B03's fixed vectors (tests/b03_ipc_vectors.c) are used as they
 * are. Time is passed in, so waits are tested without sleeping.
 * Build and run with tests/b04_room_ipc_smoke.sh.
 */
#include <stdio.h>
#include <string.h>

#include "../d_room_ipc.h"
#include "b03_ipc_vectors.h"

#define NS_PER_MS 1000000ULL
#define T0 (1000ULL * 1000 * NS_PER_MS)

static int checks;
static int failures;

static void check (int ok, int line, const char *what)
{
    checks++;
    if (!ok)
    {
	failures++;
	printf ("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(cond) check ((cond) ? 1 : 0, __LINE__, #cond)

/* B03's HELLO carries this WAD hash: bytes 0x00..0x1f */
static uint8_t vector_wad[DNET_WAD_SHA256_SIZE];

static room_t room;		/* large: keep them off the stack */
static room_ipc_t ipc;
static room_out_t out;
static uint8_t rec[IPC_MAX_RECORD_SIZE];
static size_t rec_len;

static size_t rec2_len;
static uint8_t body[DNET_MAX_BODY_SIZE];
static uint8_t frame[DNET_MAX_FRAME_SIZE];
static dnet_frame_t got_frame;
static dnet_message_t got_msg;
static dnet_decoder_t *test_decoder;

static const b03_ipc_vector_t *vector (const char *name)
{
    size_t i;

    for (i = 0; i < b03_ipc_vector_count; i++)
	if (strcmp (b03_ipc_vectors[i].name, name) == 0)
	    return &b03_ipc_vectors[i];
    printf ("FAIL: no B03 vector %s\n", name);
    failures++;
    return &b03_ipc_vectors[0];
}

static void setup (uint16_t expected)
{
    room_config_t cfg;

    memset (&cfg, 0, sizeof cfg);
    cfg.expected = expected;
    memcpy (cfg.wad_sha256, vector_wad, sizeof vector_wad);
    cfg.episode = 1;
    cfg.map = 1;
    cfg.tick_hz = 35;
    cfg.snapshot_hz = 10;
    cfg.match_seed = 0x5eed;
    CHECK (room_init (&room, &cfg) == 0);
    room_out_reset (&out);
}

/* A CLIENT_FRAME record whose frame carries raw body bytes. */
static void client_raw (uint16_t worker, uint32_t conn, uint16_t opcode,
			uint32_t request_id, uint32_t session,
			const uint8_t *raw, size_t raw_len)
{
    ipc_message_view_t v;
    size_t frame_len;

    CHECK (dnet_encode_frame (opcode, request_id, session, raw, raw_len,
			      frame, sizeof frame, &frame_len) == DNET_OK);
    memset (&v, 0, sizeof v);
    v.header.type = IPC_TYPE_CLIENT_FRAME;
    v.header.payload_len = (uint32_t)frame_len;
    v.header.worker_id = worker;
    v.header.connection_id = conn;
    v.header.generation = 1;
    v.payload = frame;
    v.payload_len = frame_len;
    CHECK (ipc_encode (&v, rec, sizeof rec, &rec_len) == IPC_OK);
}

/* A CLIENT_FRAME record with an encoded DTO body. */
static void client (uint16_t worker, uint32_t conn, uint16_t opcode,
		    uint32_t request_id, uint32_t session,
		    const dnet_message_t *m)
{
    dnet_message_t empty;
    size_t body_len;

    if (!m)
    {
	memset (&empty, 0, sizeof empty);
	m = &empty;
    }
    CHECK (dnet_encode_body (opcode, m, body, sizeof body, &body_len)
	   == DNET_OK);
    client_raw (worker, conn, opcode, request_id, session, body, body_len);
}

static room_ipc_result_t feed (uint16_t channel, uint64_t now)
{
    room_out_reset (&out);
    return room_ipc_handle (&ipc, &room, channel, rec, rec_len, now, &out);
}

/* HELLO from worker/conn; returns the session from WELCOME (0 if none) */
static uint32_t join (uint16_t worker, uint32_t conn, uint64_t now)
{
    dnet_message_t m;
    int i;

    memset (&m, 0, sizeof m);
    m.body.hello.kind = DNET_CLIENT_SIMULATED;
    m.body.hello.name_len = 3;
    memcpy (m.body.hello.wad_sha256, vector_wad, sizeof vector_wad);
    memcpy (m.body.hello.name, "bot", 4);
    client (worker, conn, DNET_OP_HELLO, conn, 0, &m);
    CHECK (feed (worker, now) == ROOM_IPC_OK);
    for (i = 0; i < out.count; i++)
	if (out.act[i].opcode == DNET_OP_WELCOME)
	    return out.act[i].session_id;
    return 0;
}

static const room_action_t *find (uint16_t opcode)
{
    int i;

    for (i = 0; i < out.count; i++)
	if (out.act[i].opcode == opcode)
	    return &out.act[i];
    return NULL;
}

/* Encode an action and read the record back as a Worker would. */
static int read_back (const room_action_t *a, uint16_t target,
		      ipc_message_view_t *v)
{
    size_t consumed;

    if (room_ipc_encode (&ipc, a, target, rec, sizeof rec, &rec_len) != 0)
	return 0;
    if (ipc_decode (IPC_ENDPOINT_WORKER, rec, rec_len, v) != IPC_OK)
	return 0;
    dnet_decoder_reset (test_decoder);
    if (dnet_decoder_feed (test_decoder, v->payload, v->payload_len,
			   &consumed) != DNET_OK
	|| dnet_decoder_next (test_decoder, &got_frame, NULL) != DNET_OK)
	return 0;
    /* a broadcast SNAPSHOT would need B's private decoding; B04a has none */
    return dnet_decode_body (got_frame.header.opcode, got_frame.body,
			     got_frame.body_len, &got_msg) == DNET_OK;
}

/* 1: B03's HELLO in, B03's WELCOME out, byte for byte */
static void test_welcome_vector (void)
{
    const b03_ipc_vector_t *hello = vector ("client_hello");
    const b03_ipc_vector_t *welcome = vector ("room_welcome");
    const room_action_t *a;

    setup (100);
    /* players 0-2 first, so the vector's HELLO gets player 3 */
    CHECK (join (0, 1, T0) != 0);
    CHECK (join (0, 2, T0) != 0);
    CHECK (join (0, 3, T0) != 0);
    room.next_session = 42;	/* the session in B03's WELCOME */

    room_out_reset (&out);
    CHECK (room_ipc_handle (&ipc, &room, 2, hello->record, hello->record_len,
			    T0, &out) == ROOM_IPC_OK);
    a = find (DNET_OP_WELCOME);
    CHECK (a != NULL);
    if (!a)
	return;
    CHECK (a->kind == ROOM_ACT_REPLY && a->body.welcome.player_id == 3);
    CHECK (room_ipc_encode (&ipc, a, 0, rec, sizeof rec, &rec_len) == 0);
    CHECK (rec_len == welcome->record_len);
    CHECK (rec_len == welcome->record_len
	   && memcmp (rec, welcome->record, rec_len) == 0);
    CHECK (room.joined == 4);
}

/* 2: CLIENT_GONE with session 0 cancels by the full route, once */
static void test_gone_vector (void)
{
    const b03_ipc_vector_t *gone = vector ("client_gone_before_welcome");

    /* continues from test 1: player 3 is on B03's route */
    room_out_reset (&out);
    CHECK (room_ipc_handle (&ipc, &room, 2, gone->record, gone->record_len,
			    T0, &out) == ROOM_IPC_OK);
    CHECK (room.joined == 3);
    CHECK (room.slot[3].state == ROOM_SLOT_FREE);

    room_out_reset (&out);
    CHECK (room_ipc_handle (&ipc, &room, 2, gone->record, gone->record_len,
			    T0, &out) == ROOM_IPC_OK);
    CHECK (room.joined == 3 && out.count == 0);
}

/* 3: only an ERROR that closes gets the close flag */
static void test_close_flag (void)
{
    const b03_ipc_vector_t *err = vector ("room_error_then_close");
    ipc_message_view_t v;
    dnet_frame_t vf;
    dnet_message_t vm;
    size_t consumed;
    const room_action_t *a;
    dnet_message_t m;
    uint32_t s0, s1;

    setup (2);
    s0 = join (0, 1, T0);
    s1 = join (1, 1, T0);
    CHECK (s0 != 0 && s1 != 0);

    /* ROOM_FULL closes */
    CHECK (join (2, 9, T0) == 0);
    a = find (DNET_OP_ERROR);
    CHECK (a && read_back (a, 0, &v));
    CHECK (v.header.flags == IPC_FLAG_CLOSE_AFTER_SEND);
    CHECK (got_msg.body.error.code == DNET_ERROR_ROOM_FULL);

    /* READY_ACK does not */
    client (0, 1, DNET_OP_READY, 50, s0, NULL);
    CHECK (feed (0, T0) == ROOM_IPC_OK);
    a = find (DNET_OP_READY_ACK);
    CHECK (a && read_back (a, 0, &v) && v.header.flags == 0);
    CHECK (got_frame.header.session_id == s0
	   && got_frame.header.request_id == 50);

    /* PONG does not, and echoes the time */
    memset (&m, 0, sizeof m);
    m.body.ping.client_monotonic_ns = 0x1122334455667788ULL;
    client (1, 1, DNET_OP_PING, 51, s1, &m);
    CHECK (feed (1, T0) == ROOM_IPC_OK);
    a = find (DNET_OP_PONG);
    CHECK (a && read_back (a, 0, &v) && v.header.flags == 0);
    CHECK (got_msg.body.ping.client_monotonic_ns == 0x1122334455667788ULL);

    /* MATCH_IN_PROGRESS on B03's route matches B03's close record */
    client (1, 1, DNET_OP_READY, 52, s1, NULL);
    CHECK (feed (1, T0) == ROOM_IPC_OK);
    room_out_reset (&out);
    room_tick (&room, T0, 1, &out);			/* COUNTDOWN */
    room_out_reset (&out);
    room_tick (&room, T0 + 5000 * NS_PER_MS, 2, &out);	/* RUNNING */
    CHECK (room.phase == DNET_PHASE_RUNNING);

    room_out_reset (&out);
    CHECK (room_ipc_handle (&ipc, &room, 2, vector ("client_hello")->record,
			    vector ("client_hello")->record_len,
			    T0, &out) == ROOM_IPC_OK);
    a = find (DNET_OP_ERROR);
    CHECK (a && read_back (a, 0, &v));
    CHECK (v.header.type == err->header.type
	   && v.header.flags == err->header.flags
	   && v.header.worker_id == err->header.worker_id
	   && v.header.connection_id == err->header.connection_id
	   && v.header.generation == err->header.generation);
    /* the text differs ("match in progress"), code and IDs do not */
    dnet_decoder_reset (test_decoder);
    CHECK (dnet_decoder_feed (test_decoder, err->record + IPC_HEADER_SIZE,
			      err->record_len - IPC_HEADER_SIZE, &consumed)
	   == DNET_OK);
    CHECK (dnet_decoder_next (test_decoder, &vf, NULL) == DNET_OK);
    CHECK (dnet_decode_body (vf.header.opcode, vf.body, vf.body_len, &vm)
	   == DNET_OK);
    CHECK (got_frame.header.opcode == vf.header.opcode
	   && got_frame.header.request_id == vf.header.request_id
	   && got_frame.header.session_id == vf.header.session_id);
    CHECK (got_msg.body.error.code == vm.body.error.code);
    CHECK (room.joined == 2 && room.phase == DNET_PHASE_RUNNING);
}

/* 4: one broadcast becomes one record per Worker */
static void test_broadcast (void)
{
    const room_action_t *a;
    ipc_message_view_t v;
    static uint8_t first[IPC_MAX_RECORD_SIZE];
    size_t first_len = 0;
    uint16_t w;

    setup (3);
    join (0, 1, T0);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (a && a->kind == ROOM_ACT_BROADCAST);
    if (!a)
	return;
    for (w = 0; w < IPC_WORKER_COUNT; w++)
    {
	CHECK (read_back (a, w, &v));
	CHECK (v.header.type == IPC_TYPE_ROOM_BROADCAST
	       && v.header.worker_id == w && v.header.flags == 0
	       && v.header.connection_id == 0 && v.header.generation == 0);
	CHECK (got_frame.header.session_id == 0
	       && got_frame.header.request_id == 0);
	CHECK (got_msg.body.room_status.joined == 1
	       && got_msg.body.room_status.expected == 3);
	if (w == 0)
	{
	    memcpy (first, rec, rec_len);
	    first_len = rec_len;
	}
	else
	{
	    /* only the worker_id bytes (8-9) differ */
	    CHECK (rec_len == first_len);
	    CHECK (memcmp (rec, first, 8) == 0
		   && memcmp (rec + 10, first + 10, rec_len - 10) == 0);
	}
    }
    /* the Room sends no SNAPSHOT through B04a */
    {
	room_action_t snap;
	memset (&snap, 0, sizeof snap);
	snap.kind = ROOM_ACT_BROADCAST;
	snap.opcode = DNET_OP_SNAPSHOT;
	CHECK (room_ipc_encode (&ipc, &snap, 0, rec, sizeof rec, &rec_len)
	       == -1);
    }
}

/* 5: bad records close the channel and change nothing */
static void test_bad_records (void)
{
    const b03_ipc_vector_t *hello = vector ("client_hello");
    static uint8_t bad[IPC_MAX_RECORD_SIZE];
    uint32_t before = ipc.bad_records;
    uint8_t raw[8];
    dnet_message_t m;
    uint32_t s0;

    setup (4);
    s0 = join (0, 1, T0);
    CHECK (room.joined == 1);

#define BAD(channel, buf, len) do { room_out_reset (&out); \
    CHECK (room_ipc_handle (&ipc, &room, (channel), (buf), (len), T0, &out) \
	   == ROOM_IPC_BAD_CHANNEL); \
    CHECK (out.count == 0 && room.joined == 1); } while (0)

    /* truncated */
    BAD (2, hello->record, hello->record_len - 1);
    /* sent on Worker 1's channel but marked Worker 2 */
    BAD (1, hello->record, hello->record_len);
    /* reserved not 0 */
    memcpy (bad, hello->record, hello->record_len);
    bad[11] = 1;
    BAD (2, bad, hello->record_len);
    /* a body byte changed: the frame CRC no longer matches */
    memcpy (bad, hello->record, hello->record_len);
    bad[hello->record_len - 1] ^= 0x20;
    BAD (2, bad, hello->record_len);
    /* a Worker-bound type sent to the Room */
    BAD (2, vector ("room_welcome")->record, vector ("room_welcome")->record_len);
    CHECK (ipc.bad_records == before + 5);
#undef BAD

    /* sound frames with bad bodies: an ERROR on that connection only */
    client_raw (0, 7, 0x0999, 60, 0, NULL, 0);
    CHECK (feed (0, T0) == ROOM_IPC_OK);
    CHECK (out.count == 1 && out.act[0].opcode == DNET_OP_ERROR
	   && out.act[0].body.error.code == DNET_ERROR_UNKNOWN_OPCODE
	   && !out.act[0].close_after && out.act[0].request_id == 60);

    memset (raw, 0, sizeof raw);	/* HELLO shorter than its prefix */
    client_raw (0, 8, DNET_OP_HELLO, 61, 0, raw, sizeof raw);
    CHECK (feed (0, T0) == ROOM_IPC_OK);
    CHECK (out.count == 1 && out.act[0].body.error.code == DNET_ERROR_BAD_FRAME
	   && out.act[0].close_after && out.act[0].session_id == 0);

    /* INPUT out of range from a bound player: INVALID_INPUT, its session */
    memset (&m, 0, sizeof m);
    m.body.input.input_seq = 1;
    CHECK (dnet_encode_body (DNET_OP_INPUT, &m, body, sizeof body, &rec2_len)
	   == DNET_OK);
    body[8] = 0x00;
    body[9] = 60;	/* forward = 60 (bytes 8-9 of the INPUT body) */
    client_raw (0, 1, DNET_OP_INPUT, 62, s0, body, rec2_len);
    CHECK (feed (0, T0) == ROOM_IPC_OK);
    CHECK (out.count == 1
	   && out.act[0].body.error.code == DNET_ERROR_INVALID_INPUT
	   && !out.act[0].close_after && out.act[0].session_id == s0);
    CHECK (room.joined == 1);
}

/* 6: losing a Worker, or a repeated CLIENT_GONE, cleans up once */
static void test_repeats (void)
{
    uint8_t gone[8];
    ipc_message_view_t v;
    uint32_t s;

    setup (4);
    join (1, 1, T0);
    join (1, 2, T0);
    s = join (2, 1, T0);
    CHECK (room.joined == 3);

    room_out_reset (&out);
    room_on_worker_lost (&room, 1, &out);
    CHECK (room.joined == 1 && out.count == 1);
    room_out_reset (&out);
    room_on_worker_lost (&room, 1, &out);
    CHECK (room.joined == 1 && out.count == 0);

    /* CLIENT_GONE with the known session, twice */
    memset (gone, 0, sizeof gone);
    gone[0] = (uint8_t)(s >> 24);
    gone[1] = (uint8_t)(s >> 16);
    gone[2] = (uint8_t)(s >> 8);
    gone[3] = (uint8_t)s;
    gone[5] = 1;		/* reason */
    memset (&v, 0, sizeof v);
    v.header.type = IPC_TYPE_CLIENT_GONE;
    v.header.payload_len = sizeof gone;
    v.header.worker_id = 2;
    v.header.connection_id = 1;
    v.header.generation = 1;
    v.payload = gone;
    v.payload_len = sizeof gone;
    CHECK (ipc_encode (&v, rec, sizeof rec, &rec_len) == IPC_OK);
    CHECK (feed (2, T0) == ROOM_IPC_OK);
    CHECK (room.joined == 0);
    CHECK (feed (2, T0) == ROOM_IPC_OK);
    CHECK (room.joined == 0 && out.count == 0);
}

/* 7: a lobby wait longer than 6 s keeps PING/PONG going, then starts */
static void test_long_lobby (void)
{
    dnet_message_t m;
    uint32_t sa, sb;
    uint64_t t;
    int pongs = 0;

    setup (2);
    sa = join (0, 1, T0);
    for (t = T0; t <= T0 + 8000 * NS_PER_MS; t += 2000 * NS_PER_MS)
    {
	memset (&m, 0, sizeof m);
	m.body.ping.client_monotonic_ns = t;
	client (0, 1, DNET_OP_PING, 100, sa, &m);
	CHECK (feed (0, t) == ROOM_IPC_OK);
	if (find (DNET_OP_PONG)
	    && find (DNET_OP_PONG)->body.ping.client_monotonic_ns == t)
	    pongs++;
	room_out_reset (&out);
	room_tick (&room, t, 0, &out);
	CHECK (room.phase == DNET_PHASE_LOBBY);
    }
    CHECK (pongs == 5);

    /* the second player comes 8 s later; both READY, then the match */
    t = T0 + 8000 * NS_PER_MS;
    sb = join (3, 1, t);
    CHECK (sb != 0);
    client (0, 1, DNET_OP_READY, 101, sa, NULL);
    CHECK (feed (0, t) == ROOM_IPC_OK);
    client (3, 1, DNET_OP_READY, 102, sb, NULL);
    CHECK (feed (3, t) == ROOM_IPC_OK);
    room_out_reset (&out);
    room_tick (&room, t, 1, &out);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);
    room_out_reset (&out);
    room_tick (&room, t + 5000 * NS_PER_MS, 2, &out);
    CHECK (room.phase == DNET_PHASE_RUNNING && find (DNET_OP_MATCH_START));
}

/* 8: STATS is counted and changes nothing; 9: INPUT round trip */
static void test_stats_and_input (void)
{
    const b03_ipc_vector_t *stats = vector ("worker_stats");
    const room_action_t *a;
    ipc_message_view_t v;
    dnet_message_t m;
    uint32_t s0, s1;

    setup (2);
    s0 = join (2, 5, T0);
    s1 = join (0, 1, T0);
    room_out_reset (&out);
    CHECK (room_ipc_handle (&ipc, &room, 2, stats->record, stats->record_len,
			    T0, &out) == ROOM_IPC_OK);
    CHECK (out.count == 0 && ipc.stats_records[2] == 1);

    client (2, 5, DNET_OP_READY, 1, s0, NULL);
    feed (2, T0);
    client (0, 1, DNET_OP_READY, 2, s1, NULL);
    feed (0, T0);
    room_out_reset (&out);
    room_tick (&room, T0, 10, &out);
    room_out_reset (&out);
    room_tick (&room, T0 + 5000 * NS_PER_MS, 11, &out);
    CHECK (room.phase == DNET_PHASE_RUNNING);

    memset (&m, 0, sizeof m);
    m.body.input.input_seq = 7;
    m.body.input.forward = 25;
    m.body.input.buttons = DNET_BUTTON_FIRE;
    client (2, 5, DNET_OP_INPUT, 3, s0, &m);
    CHECK (feed (2, T0 + 5000 * NS_PER_MS) == ROOM_IPC_OK);
    a = find (DNET_OP_INPUT_ACK);
    CHECK (a && read_back (a, 0, &v));
    CHECK (v.header.worker_id == 2 && v.header.connection_id == 5);
    CHECK (got_frame.header.session_id == s0
	   && got_frame.header.request_id == 3);
    CHECK (got_msg.body.input_ack.input_seq == 7
	   && got_msg.body.input_ack.accept_tick == 11
	   && got_msg.body.input_ack.status == DNET_INPUT_ACCEPTED);

    /* the same input_seq again: refused, so no second shot */
    client (2, 5, DNET_OP_INPUT, 4, s0, &m);
    CHECK (feed (2, T0 + 5000 * NS_PER_MS) == ROOM_IPC_OK);
    a = find (DNET_OP_ERROR);
    CHECK (a && a->body.error.code == DNET_ERROR_INVALID_INPUT);
    CHECK (find (DNET_OP_INPUT_ACK) == NULL);
}

int main (void)
{
    int i;

    for (i = 0; i < (int)DNET_WAD_SHA256_SIZE; i++)
	vector_wad[i] = (uint8_t)i;
    test_decoder = dnet_decoder_create ();
    if (!test_decoder || room_ipc_init (&ipc) != 0)
    {
	printf ("FAIL: cannot allocate decoders\n");
	return 1;
    }

    test_welcome_vector ();
    test_gone_vector ();
    test_close_flag ();
    test_broadcast ();
    test_bad_records ();
    test_repeats ();
    test_long_lobby ();
    test_stats_and_input ();

    room_ipc_free (&ipc);
    dnet_decoder_destroy (test_decoder);
    printf ("B04a room IPC: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
