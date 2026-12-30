#ifndef PSPOTIFY_PSP_COMPAT_H
#define PSPOTIFY_PSP_COMPAT_H

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef AI_PASSIVE
#define AI_PASSIVE 0x0001
#endif
#ifndef AI_CANONNAME
#define AI_CANONNAME 0x0002
#endif
#ifndef AI_ALL
#define AI_ALL 0x0010
#endif
#ifndef AI_ADDRCONFIG
#define AI_ADDRCONFIG 0x0020
#endif
#ifndef AF_INET6
#define AF_INET6 10
#endif
#ifndef FIONREAD
#define FIONREAD 0x541B
#endif

static inline int psp_ioctl(int fd, unsigned long req, void *argp) {
    if (req == FIONREAD && argp) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv = { 0, 0 };
        int rc = select(fd + 1, &rfds, NULL, NULL, &tv);
        *(int *)argp = (rc > 0 && FD_ISSET(fd, &rfds)) ? 1 : 0;
        return 0;
    }
    return -1;
}
#define ioctl psp_ioctl

struct psp_addrinfo {
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    socklen_t ai_addrlen;
    struct sockaddr *ai_addr;
    char *ai_canonname;
    struct psp_addrinfo *ai_next;
};

#define addrinfo psp_addrinfo

static inline int psp_getaddrinfo(const char *node, const char *service,
                                  const struct psp_addrinfo *hints,
                                  struct psp_addrinfo **res) {
    if (res) {
        *res = NULL;
    }
    if (!node || !res) {
        return -1;
    }

    struct in_addr ip;
    if (inet_aton(node, &ip) == 0) {
        struct hostent *he = gethostbyname(node);
        if (!he || !he->h_addr_list[0]) {
            return -1;
        }
        memcpy(&ip, he->h_addr_list[0], sizeof(ip));
    }

    struct psp_addrinfo *ai = (struct psp_addrinfo *)calloc(1, sizeof(struct psp_addrinfo));
    struct sockaddr_in *sa = (struct sockaddr_in *)calloc(1, sizeof(struct sockaddr_in));
    if (!ai || !sa) {
        free(ai);
        free(sa);
        return -1;
    }

    sa->sin_family = AF_INET;
    sa->sin_port = service ? htons((unsigned short)atoi(service)) : 0;
    sa->sin_addr = ip;

    ai->ai_family = AF_INET;
    ai->ai_socktype = hints ? hints->ai_socktype : SOCK_STREAM;
    ai->ai_protocol = hints ? hints->ai_protocol : 0;
    ai->ai_addrlen = sizeof(struct sockaddr_in);
    ai->ai_addr = (struct sockaddr *)sa;
    *res = ai;
    return 0;
}

static inline void psp_freeaddrinfo(struct psp_addrinfo *res) {
    while (res) {
        struct psp_addrinfo *next = res->ai_next;
        free(res->ai_addr);
        free(res);
        res = next;
    }
}

#define getaddrinfo  psp_getaddrinfo
#define freeaddrinfo psp_freeaddrinfo

#ifdef __cplusplus
}
#endif

#endif /* PSPOTIFY_PSP_COMPAT_H */
