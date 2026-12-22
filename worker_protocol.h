#ifndef COINTOSS_WORKER_PROTOCOL_H
#define COINTOSS_WORKER_PROTOCOL_H

enum { COINTOSS_REQUEST = 1, COINTOSS_OK = 0, COINTOSS_FAILED = 1 };
enum { COINTOSS_CHANNEL_FD = 3 };

struct cointoss_reply {
	unsigned char status;
	unsigned char value;
};

#endif
