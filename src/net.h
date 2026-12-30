/* Character.AI over libcurl. Unofficial: it can change. All calls block: run them off the drawing thread. */
#include <stddef.h>
extern volatile int net_cancel;                 /* set to stop the call in progress */
int net_start(void);                            /* 0 if the network stack could not start */
void net_set_token(const char *token);
void net_uuid(char out[37]);
/* GET -> the body (free it), or NULL and why */
char *net_get(const char *url, char *error, int errorSize);
/* One command on the chat WebSocket. handler: 1 = the answer is complete, -1 = it has set error itself. */
int net_command(const char *json, int (*handler)(const char *reply), char *error, int errorSize);
