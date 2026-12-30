// SPDX-License-Identifier: GPL-2.0-or-later
/* HTGET.EXE http://server[:port]/path [file]: copy a file from a web server to the disk */
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "lwip/tcp.h"
#include "lwip/apps/http_client.h"

#define UNKNOWN 0xffffffffu		/* length: the server did not tell it */
static uint8_t buffer[65536];
static unsigned used;
static int file, disk_error, done;
static httpc_result_t result;
static uint32_t status;
static uint64_t size;
static uint32_t length = UNKNOWN;

static void flush(void)
{
	if (used && !disk_error && write(file, buffer, used) != (int)used)
		disk_error = 1;
	used = 0;
}

static err_t receive(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err)
{
	(void)arg, (void)err;
	if (!p)
		return ERR_OK;
	for (struct pbuf *q = p; q; q = q->next) {
		if (used + q->len > sizeof(buffer))
			flush();
		memcpy(buffer + used, q->payload, q->len);
		used += q->len, size += q->len;
	}
	altcp_recved(pcb, p->tot_len);
	pbuf_free(p);
	return ERR_OK;
}

static err_t headers(httpc_state_t *c, void *arg, struct pbuf *h, uint16_t len, uint32_t content)
{
	char line[16] = "";

	(void)c, (void)arg, (void)len;
	pbuf_copy_partial(h, line, sizeof(line) - 1, 0);
	status = atoi(line + 9);			/* HTTP/1.1 200 */
	length = content;
	return ERR_OK;
}

static void finished(void *arg, httpc_result_t r, uint32_t got, uint32_t server, err_t err)
{
	(void)arg, (void)got, (void)server, (void)err;
	result = r, done = 1;
}

int main(int argc, char **argv)
{
	const char *error;
	static httpc_connection_t settings = { .headers_done_fn = headers, .result_fn = finished };
	char server[128], *path, *name, *colon;
	unsigned port = 80, n;
	uint64_t t;
	httpc_state_t *c;
	ip_addr_t address;

	if (argc < 2 || argc > 3 || strncmp(argv[1], "http://", 7))
		return printf("HTGET http://server[:port]/path [file]\n"), 1;
	path = strchr(argv[1] + 7, '/');
	n = path ? (unsigned)(path - argv[1] - 7) : strlen(argv[1] + 7);
	if (!path)
		path = "/";
	name = argc == 3 ? argv[2] : strrchr(path, '/') + 1;
	if (n >= sizeof(server) || !*name)
		return printf("Give the name of the file too.\n"), 1;
	memcpy(server, argv[1] + 7, n), server[n] = 0;
	colon = strchr(server, ':');
	if (colon)
		*colon = 0, port = atoi(colon + 1);
	error = net_start(0, 15);
	if (error)
		return printf("%s\n", error), 1;
	if (net_lookup(server, &address))
		return printf("Unknown name: %s\n", server), 1;
	file = open(name, O_CREAT | O_TRUNC | O_WRONLY | O_BINARY, 0666);
	if (file < 0)
		return printf("Cannot make %s\n", name), 1;
	t = net_microseconds();
	if (httpc_get_file_dns(server, port, path, &settings, receive, NULL, &c) != ERR_OK)
		result = HTTPC_RESULT_ERR_CONNECT;
	else
		while (!done)
			net_poll();
	flush();
	if (close(file))
		disk_error = 1;
	t = net_microseconds() - t;
	if (disk_error)
		printf("Cannot write %s, is the disk full?\n", name);
	else if (result != HTTPC_RESULT_OK && !(result == HTTPC_RESULT_ERR_CLOSED && length == UNKNOWN))
		printf("The transfer failed (error %d, HTTP status %lu)\n", result, (unsigned long)status);
	else if (status != 200)
		printf("The server says: %lu\n", (unsigned long)status);
	else if (length != UNKNOWN && length != size)
		printf("Only %lu of %lu bytes came.\n", (unsigned long)size, (unsigned long)length);
	else {
		printf("%s: %lu bytes, %lu KB/s\n", name, (unsigned long)size, (unsigned long)(size * 1000 / (t + 1)));
		return 0;
	}
	unlink(name);
	return 1;
}
