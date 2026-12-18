#include "i_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        puts("Usage: doom-server [--config FILE] [--listen IPV4] [--port PORT]");
        puts("                   [--workers 4] [--expected-players COUNT] [--wad FILE]");
        puts("                   [--episode N] [--map N] [--log-root DIR] [--log-level LEVEL]");
        puts("                   [--log-queue N] [--log-rotate-bytes N] [--log-backups N]");
        puts("B01 starts the Master, Room and four Worker processes and checks readiness.");
        return EXIT_SUCCESS;
    }

    i_server_config_t config;
    i_server_config_error_t error;
    if (i_server_config_parse(argc, argv, &config, &error) != I_SERVER_CONFIG_OK) {
        if (error.line != 0) {
            fprintf(stderr, "doom-server: config line %zu: %s: %s\n",
                    error.line, error.field, error.message);
        } else {
            fprintf(stderr, "doom-server: %s: %s\n", error.field, error.message);
        }
        return EXIT_FAILURE;
    }
    return i_server_run(&config);
}
