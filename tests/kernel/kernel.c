/* kernel.c : the test kernel of boot : prints what it received on the ACIA0, polled.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "boot.h"

#define ACIA(n)         (*(volatile uint8_t *) (0xFFFEE000UL + (n)))

uint8_t             entry_cc;
uint32_t            entry_magic;
const struct boot_info *entry_info;

static char         zeroed[5000];               /* .bss */
static char         initialised[] = "data";

static void put(char c)
{
    while((ACIA(0) & 0x02) == 0)
    {
    }

    ACIA(1) = (uint8_t) c;
}

static void text(const char *s)
{
    while(*s != '\0')
    {
        put(*s++);
    }
}

static void hex(uint32_t v)
{
    int i;

    for(i = 28; i >= 0; i -= 4)
    {
        put("0123456789abcdef"[(v >> i) & 15]);
    }
}

static void line(const char *name, uint32_t v)
{
    text(name);
    put('=');
    hex(v);
    text("\r\n");
}

static void string(const char *name, uint32_t s)
{
    text(name);
    text("=[");
    text((const char *) s);
    text("]\r\n");
}

void kmain(void)
{
    const struct boot_info      *b = entry_info;
    const struct boot_module    *m;
    uint32_t                    i, k, sum = 0;

    for(i = 0; i < sizeof zeroed; i++)
    {
        sum |= (uint8_t) zeroed[i];
    }

    text("\r\nKERNEL\r\n");
    line("magic", entry_magic);
    line("cc", entry_cc);
    line("bss", sum);
    string("data", (uint32_t) initialised);
    line("binfo", b->magic);
    line("version", b->version);
    line("memory", b->memory_mb);
    line("cpus", b->cpus);
    line("mhz", b->mhz);
    line("console", b->console);
    string("cmdline", b->cmdline);
    string("osflags", b->osflags);
    string("device", b->device);
    string("file", b->file);
    string("serial", b->serial);
    line("start", b->kernel_start);
    line("end", b->kernel_end);
    line("modules", b->module_count);
    line("free", b->free_from);
    line("info", (uint32_t) b);

    m = (const struct boot_module *) b->modules;

    for(i = 0; i < b->module_count; i++)
    {
        sum = 0;

        for(k = m[i].start; k < m[i].end; k++)
        {
            sum = sum * 31 + *(const uint8_t *) k;
        }

        line("module", m[i].start);
        line("size", m[i].end - m[i].start);
        line("sum", sum);
        string("args", m[i].cmdline);
    }

    text("END\r\n");
}
