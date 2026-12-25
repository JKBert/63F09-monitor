/* net.h : the network of the SRM console (boot by TFTP). Copyright (C) 2026 Dr.
   BERTRAND Joël, Claude */
#ifndef NET_H
#define NET_H

#include "fs.h"

#define FRAME_MAX       1514	/* without the CRC */

/* ether.c : ewa0 the Ethernet of the SoC (63F62), ewb0 the one of the companion
   (63F63). Frames without the CRC. */
/* 0 : done ; else a message is printed */
int ether_open(unsigned unit, const uint8_t *mac);
/* the controller stops : before a system starts */
void ether_close(void);
int ether_send(const uint8_t *frame, unsigned n);	/* 0 : done */
unsigned ether_receive(uint8_t *frame);	/* FRAME_MAX bytes ; 0 : nothing */

/* net.c */
extern const struct filesystem tftp_fs;	/* the files of the server */

int net_device(const char *name);	/* 1 : "ewa0" or "ewb0" */
/* 0 : an address is there ; else a message is printed */
int net_open(const char *device);
void net_close(void);
/* the name the server gives ; empty : none */
const char *net_server_file(void);
/* the file is read into memory ; 0 : done */
int net_find(const char *path, struct node *n);
/* 1 : no file of the network is there */
int net_memory_free(uint32_t address, uint32_t size);
int parse_ip(const char *s, uint32_t *ip);	/* 0 : done */
/* 1 : ones then zeros, /1 to /30 */
int mask_valid(uint32_t mask);
/* 1 : it may be the address of a machine (not 0.x, 127.x, multicast or above) */
int host_valid(uint32_t ip);
void show_network(void);

#endif
