/* Yo-Kai World Online native client.
 * Development transport: plain HTTP/WebSocket is deliberately restricted to loopback.
 * A TLS transport must replace this before using a remote server.
 */
#ifndef YWO_CLIENT_H
#define YWO_CLIENT_H
#include <stddef.h>

void ywo_client_connect(const char *username, const char *password);
void ywo_client_disconnect(void);
void ywo_client_move(float x, float y, float z);
int ywo_client_connected(void);
int ywo_client_player_count(void);
void ywo_client_status(char *out, size_t size);
void ywo_client_username(char *out, size_t size);
void ywo_client_roster(char *out, size_t size);
#endif
