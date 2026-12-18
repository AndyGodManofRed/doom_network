#define _POSIX_C_SOURCE 200809L
#include "../i_server.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ARG_COUNT(args) ((int)(sizeof(args) / sizeof((args)[0])))

static void write_file(const char *path, const char *bytes, size_t length)
{
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fwrite(bytes, 1, length, file) == length);
    assert(fclose(file) == 0);
}

static void write_config(const char *contents)
{
    write_file("server.conf", contents, strlen(contents));
}

static void check_failure(int argc, char *const argv[], i_server_config_result_t result,
                          size_t line, const char *field)
{
    i_server_config_t config;
    unsigned char before[sizeof config];
    memset(&config, 0xa5, sizeof config);
    memcpy(before, &config, sizeof config);
    i_server_config_error_t error;
    assert(i_server_config_parse(argc, argv, &config, &error) == result);
    assert(memcmp(&config, before, sizeof config) == 0);
    assert(error.message != NULL && error.line == line);
    assert(error.field != NULL && strcmp(error.field, field) == 0);
}

static void test_defaults(void)
{
    i_server_config_t config;
    i_server_config_error_t error = { .line = 99, .field = "stale", .message = "stale" };
    char *args[] = { "doom-server" };
    assert(i_server_config_parse(ARG_COUNT(args), args, &config, &error) == I_SERVER_CONFIG_OK);
    assert(strcmp(config.listen_address, "127.0.0.1") == 0 && config.port == 55029);
    assert(config.workers == 4 && config.expected_players == 100);
    assert(config.episode == 1 && config.map == 1 && strcmp(config.wad_path, "./doom1.wad") == 0);
    assert(strcmp(config.log_root, "artifacts") == 0 && config.log_level == N_LOG_INFO);
    assert(config.log_queue == 1024 && config.log_rotate_bytes == 5u * 1024 * 1024);
    assert(config.log_backups == 2);
    assert(error.line == 0 && error.field == NULL && error.message == NULL);
}

static void test_file_and_cli(void)
{
    write_config("  # server config\r\n"
                 "\t\r\n"
                 " listen = 0.0.0.0 \r\n"
                 "port=12345\n"
                 "workers = 4\n"
                 "expected_players=10\n"
                 "wad = fixture copy.wad\n"
                 "episode=2\n"
                 "map=5\n"
                 "log_root=run logs/\xe6\xb8\xac\xe8\xa9\xa6\n"
                 "log_level=DEBUG\n"
                 "log_queue=25\n"
                 "log_rotate_bytes=65536\n"
                 "log_backups=4");
    i_server_config_t config;
    char *from_file[] = { "doom-server", "--config", "server.conf" };
    assert(i_server_config_parse(ARG_COUNT(from_file), from_file, &config, NULL) == I_SERVER_CONFIG_OK);
    assert(strcmp(config.listen_address, "0.0.0.0") == 0 && config.port == 12345);
    assert(config.expected_players == 10 && config.workers == 4);
    assert(strcmp(config.wad_path, "fixture copy.wad") == 0 && config.episode == 2 && config.map == 5);
    assert(strcmp(config.log_root, "run logs/\xe6\xb8\xac\xe8\xa9\xa6") == 0);
    assert(config.log_level == N_LOG_DEBUG && config.log_queue == 25);
    assert(config.log_rotate_bytes == 65536 && config.log_backups == 4);

    char *override[] = {
        "doom-server", "--port", "65535", "--listen", "192.0.2.155",
        "--config", "server.conf", "--expected-players", "1", "--wad", "doom1.wad",
        "--workers", "4", "--episode", "4", "--map", "9", "--log-root", "local logs",
        "--log-level", "OFF", "--log-queue", "1", "--log-rotate-bytes", "1", "--log-backups", "0"
    };
    assert(i_server_config_parse(ARG_COUNT(override), override, &config, NULL) == I_SERVER_CONFIG_OK);
    assert(config.port == 65535 && strcmp(config.listen_address, "192.0.2.155") == 0);
    assert(config.workers == 4 && config.expected_players == 1 && config.episode == 4 && config.map == 9);
    assert(strcmp(config.wad_path, "doom1.wad") == 0 && strcmp(config.log_root, "local logs") == 0);
    assert(config.log_level == N_LOG_OFF && config.log_queue == 1);
    assert(config.log_rotate_bytes == 1 && config.log_backups == 0);

    char *no_file[] = { "doom-server", "--port", "1", "--expected-players", "2" };
    assert(i_server_config_parse(ARG_COUNT(no_file), no_file, &config, NULL) == I_SERVER_CONFIG_OK);
    assert(config.port == 1 && config.expected_players == 2 && config.log_level == N_LOG_INFO);
}

static void test_invalid_config(void)
{
    const struct {
        const char *settings;
        const char *field;
    } cases[] = {
        { "  =yes\n", "config" },
        { "missing_equals\n", "config" },
        { "unrecognized=1\n", "config" },
        { "\xe6\xb8\xac=1\n", "config" },
        { "listen=127.0.0\n", "listen" },
        { "listen=::1\n", "listen" },
        { "port=0\n", "port" },
        { "port=65536\n", "port" },
        { "port=0x10\n", "port" },
        { "port=+1\n", "port" },
        { "port=1 # text\n", "port" },
        { "workers=3\n", "workers" },
        { "expected_players=0\n", "expected_players" },
        { "expected_players=101\n", "expected_players" },
        { "episode=5\n", "episode" },
        { "map=10\n", "map" },
        { "wad=   \n", "wad" },
        { "log_root=\n", "log_root" },
        { "log_level=TRACE\n", "log_level" },
        { "log_queue=0\n", "log_queue" },
        { "log_queue=1025\n", "log_queue" },
        { "log_rotate_bytes=0\n", "log_rotate_bytes" },
        { "log_rotate_bytes=999999999999999999999999999999\n", "log_rotate_bytes" },
        { "log_backups=33\n", "log_backups" }
    };
    char *args[] = { "doom-server", "--config", "server.conf" };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        write_config(cases[i].settings);
        check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 1, cases[i].field);
    }
    write_config("port=1234\n# comment\nport=4567\n");
    check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 3, "port");

    write_config("# comment\nport=99999\n");
    char *override[] = { "doom-server", "--config", "server.conf", "--port", "1234" };
    check_failure(ARG_COUNT(override), override, I_SERVER_CONFIG_INVALID, 2, "port");
}

static void test_line_encoding_and_length(void)
{
    char *args[] = { "doom-server", "--config", "server.conf" };
    i_server_config_t config;
    /* Four-byte Unicode path works without relying on a process locale. */
    write_config("log_root=\xf0\x9f\x8e\xae\n");
    assert(i_server_config_parse(ARG_COUNT(args), args, &config, NULL) == I_SERVER_CONFIG_OK);
    assert(strcmp(config.log_root, "\xf0\x9f\x8e\xae") == 0);

    const char *invalid[] = {
        "log_root=\xc0\x80\n", "log_root=\xe0\x9f\x80\n", "#\xed\xa0\x80\n",
        "log_root=\xf4\x90\x80\x80\n", "log_root=\xf0\x9f\n", "#\x80\n"
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        write_config(invalid[i]);
        check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 1, "config");
    }
    static const char with_nul[] = "# first line\nport=421\0ignored\n";
    write_file("server.conf", with_nul, sizeof with_nul - 1);
    check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 2, "config");

    char line[I_SERVER_CONFIG_LINE_MAX + 3];
    memset(line, 'x', sizeof line);
    line[0] = '#';
    line[I_SERVER_CONFIG_LINE_MAX] = '\r';
    line[I_SERVER_CONFIG_LINE_MAX + 1] = '\n';
    write_file("server.conf", line, I_SERVER_CONFIG_LINE_MAX + 2);
    assert(i_server_config_parse(ARG_COUNT(args), args, &config, NULL) == I_SERVER_CONFIG_OK);
    write_file("server.conf", line, I_SERVER_CONFIG_LINE_MAX);
    assert(i_server_config_parse(ARG_COUNT(args), args, &config, NULL) == I_SERVER_CONFIG_OK);
    line[I_SERVER_CONFIG_LINE_MAX] = 'x';
    write_file("server.conf", line, I_SERVER_CONFIG_LINE_MAX + 2);
    check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 1, "config");
    write_file("server.conf", line, I_SERVER_CONFIG_LINE_MAX + 1);
    check_failure(ARG_COUNT(args), args, I_SERVER_CONFIG_INVALID, 1, "config");
}

static void test_invalid_cli_and_files(void)
{
    char *unknown[] = { "doom-server", "--bad-option", "value" };
    check_failure(ARG_COUNT(unknown), unknown, I_SERVER_CONFIG_INVALID, 0, "CLI");
    char *missing[] = { "doom-server", "--port", "--expected-players", "2" };
    check_failure(ARG_COUNT(missing), missing, I_SERVER_CONFIG_INVALID, 0, "--port");
    char *duplicate[] = { "doom-server", "--port", "3", "--port", "4" };
    check_failure(ARG_COUNT(duplicate), duplicate, I_SERVER_CONFIG_INVALID, 0, "--port");
    char *duplicate_config[] = { "doom-server", "--config", "a.conf", "--config", "b.conf" };
    check_failure(ARG_COUNT(duplicate_config), duplicate_config, I_SERVER_CONFIG_INVALID, 0, "--config");
    char *bad_value[] = { "doom-server", "--expected-players", "4294967296" };
    check_failure(ARG_COUNT(bad_value), bad_value, I_SERVER_CONFIG_INVALID, 0, "--expected-players");
    char *bad_utf8[] = { "doom-server", "--log-root", "\x80" };
    check_failure(ARG_COUNT(bad_utf8), bad_utf8, I_SERVER_CONFIG_INVALID, 0, "--log-root");

    char *no_config[] = { "doom-server", "--config", "absent.conf" };
    check_failure(ARG_COUNT(no_config), no_config, I_SERVER_CONFIG_IO, 0, "--config");
    char *fifo_config[] = { "doom-server", "--config", "pipe" };
    check_failure(ARG_COUNT(fifo_config), fifo_config, I_SERVER_CONFIG_IO, 0, "--config");
    char *dir_wad[] = { "doom-server", "--wad", "." };
    check_failure(ARG_COUNT(dir_wad), dir_wad, I_SERVER_CONFIG_IO, 0, "--wad");

    write_config("# WAD specified below\nwad=missing.wad\n");
    char *file_wad[] = { "doom-server", "--config", "server.conf" };
    check_failure(ARG_COUNT(file_wad), file_wad, I_SERVER_CONFIG_IO, 2, "wad");
    char *override[] = { "doom-server", "--config", "server.conf", "--wad", "doom1.wad" };
    i_server_config_t config;
    assert(i_server_config_parse(ARG_COUNT(override), override, &config, NULL) == I_SERVER_CONFIG_OK);
}

int main(void)
{
    const int cwd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(cwd >= 0);
    char dir[] = "/tmp/doom-b01-config.XXXXXX";
    assert(mkdtemp(dir) != NULL && chdir(dir) == 0);
    write_file("doom1.wad", "fixture", 7);
    write_file("fixture copy.wad", "fixture", 7);
    assert(mkfifo("pipe", 0600) == 0);

    test_defaults();
    test_file_and_cli();
    test_invalid_config();
    test_line_encoding_and_length();
    test_invalid_cli_and_files();

    assert(unlink("doom1.wad") == 0 && unlink("fixture copy.wad") == 0);
    assert(unlink("server.conf") == 0 && unlink("pipe") == 0);
    assert(fchdir(cwd) == 0 && close(cwd) == 0 && rmdir(dir) == 0);
    puts("B01 server config: defaults, overrides, malformed input, line bounds and file checks passed");
    return 0;
}
