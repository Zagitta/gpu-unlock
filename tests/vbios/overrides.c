// SPDX-License-Identifier: GPL-2.0-only
#define _DEFAULT_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Userspace test harness that compiles the real recipes.c and overrides.c
 * against minimal kernel shims and links vbios.c directly. */
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint64_t resource_size_t;
typedef int64_t loff_t;
typedef int64_t ssize_t;
#define GPU_UNLOCK_U32_DEFINED

#define __iomem
#define GFP_KERNEL 0
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define READ_ONCE(x) (x)
#define LINUX_VERSION_CODE 0x060d00
#define KERNEL_VERSION(a, b, c) (((a) << 16) + ((b) << 8) + (c))
#define container_of(ptr, type, member) \
	((type *)((char *)(ptr) - offsetof(type, member)))

#define module_param(name, type, perm)
#define MODULE_PARM_DESC(name, desc)
#define DEFINE_MUTEX(name) int name
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))

#define pci_info(pdev, ...) ((void)(pdev))
#define pci_warn(pdev, ...) ((void)(pdev))
#define pci_err(pdev, ...) ((void)(pdev))

#define BUS_NOTIFY_BOUND_DRIVER 4
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define MODULE_STATE_COMING 1
#define UMH_WAIT_PROC 2

#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)

struct list_head {
	struct list_head *next, *prev;
};

#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)

static inline void INIT_LIST_HEAD(struct list_head *list)
{
	list->next = list;
	list->prev = list;
}

static inline int list_empty(const struct list_head *head)
{
	return head->next == head;
}

static inline void list_add_tail(struct list_head *entry, struct list_head *head)
{
	struct list_head *prev = head->prev;

	entry->next = head;
	entry->prev = prev;
	prev->next = entry;
	head->prev = entry;
}

static inline void list_del(struct list_head *entry)
{
	entry->prev->next = entry->next;
	entry->next->prev = entry->prev;
	entry->next = entry->prev = NULL;
}

static inline void list_move_tail(struct list_head *entry, struct list_head *head)
{
	list_del(entry);
	list_add_tail(entry, head);
}

static inline void list_splice_tail_init(struct list_head *list, struct list_head *head)
{
	if (list_empty(list))
		return;
	list->next->prev = head->prev;
	head->prev->next = list->next;
	list->prev->next = head;
	head->prev = list->prev;
	INIT_LIST_HEAD(list);
}

#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, typeof(*(pos)), member)
#define list_for_each_entry(pos, head, member) \
	for (pos = list_first_entry(head, typeof(*pos), member); \
	     &pos->member != (head); \
	     pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
	for (pos = list_first_entry(head, typeof(*pos), member), \
	     n = list_next_entry(pos, member); \
	     &pos->member != (head); \
	     pos = n, n = list_next_entry(n, member))

static void *kzalloc(size_t size, int flags) { (void)flags; return calloc(1, size); }
static void *kcalloc(size_t n, size_t size, int flags) { (void)flags; return calloc(n, size); }
static void *kmalloc_array(size_t n, size_t size, int flags) { (void)flags; return calloc(n, size); }
static void *kvmalloc(size_t size, int flags) { (void)flags; return malloc(size); }
static void kfree(const void *p) { free((void *)p); }
static void kvfree(const void *p) { free((void *)p); }

static int scnprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	if (!size)
		return 0;
	va_start(ap, fmt);
	n = vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	if (n < 0)
		return 0;
	return (size_t)n >= size ? (int)(size - 1) : n;
}

struct module { int state; };
struct device_driver { const char *name; struct module *owner; };
struct device { struct device_driver *driver; };
struct pci_bus { unsigned int domain, number; };
struct pci_dev {
	struct device dev;
	struct pci_bus *bus;
	unsigned int devfn;
	char name[20];
	const u8 *rom;
	size_t rom_size;
	u32 subrevision;
};

static struct pci_dev *to_pci_dev(struct device *d) { return container_of(d, struct pci_dev, dev); }
static const char *pci_name(const struct pci_dev *p) { return p->name; }
static unsigned int pci_domain_nr(const struct pci_bus *b) { return b->domain; }
static struct pci_dev *pci_dev_get(struct pci_dev *p) { return p; }
static void pci_dev_put(struct pci_dev *p) { (void)p; }

struct file;
struct kobject { const char *name; };
struct attribute { const char *name; unsigned int mode; };
struct bin_attribute {
	struct attribute attr;
	size_t size;
	void *private;
	ssize_t (*read)(struct file *, struct kobject *, const struct bin_attribute *,
			char *, loff_t, size_t);
	ssize_t (*write)(struct file *, struct kobject *, const struct bin_attribute *,
			 char *, loff_t, size_t);
};

#define __BIN_ATTR(_name, _mode, _read, _write, _size) { \
	.attr = { .name = #_name, .mode = _mode }, \
	.read = _read, .write = _write, .size = _size, \
}
static void sysfs_bin_attr_init(struct bin_attribute *a) { (void)a; }
static ssize_t memory_read_from_buffer(void *to, size_t count, loff_t *ppos,
				       const void *from, size_t available)
{
	if (*ppos < 0 || (size_t)*ppos >= available)
		return 0;
	if (count > available - (size_t)*ppos)
		count = available - (size_t)*ppos;
	memcpy(to, (const u8 *)from + *ppos, count);
	*ppos += (loff_t)count;
	return (ssize_t)count;
}

struct notifier_block {
	int (*notifier_call)(struct notifier_block *, unsigned long, void *);
};
struct bus_type { int dummy; };
static struct bus_type pci_bus_type;
static struct kobject root_kobj = { "kernel" }, dir_kobj = { "gpu_unlock" }, fw_kobj = { "overrides" };
static struct kobject *kernel_kobj = &root_kobj;

/* Captured sysfs files and UMH calls for test assertions. */
#define MAX_SYSFS_FILES 1024
static const struct bin_attribute *sysfs_fw_files[MAX_SYSFS_FILES];
static size_t sysfs_fw_count;
static const struct bin_attribute *sysfs_conf_file;

static char umh_argv[32][64];
static size_t umh_argc;

static struct kobject *kobject_create_and_add(const char *name, struct kobject *parent)
{
	(void)parent;
	if (!strcmp(name, "gpu_unlock"))
		return &dir_kobj;
	if (!strcmp(name, "overrides"))
		return &fw_kobj;
	return NULL;
}
static void kobject_del(struct kobject *k) { (void)k; }
static void kobject_put(struct kobject *k) { (void)k; }

static int sysfs_create_bin_file(struct kobject *kobj, const struct bin_attribute *attr)
{
	if (kobj == &fw_kobj) {
		for (size_t i = 0; i < sysfs_fw_count; i++)
			if (!strcmp(sysfs_fw_files[i]->attr.name, attr->attr.name))
				return -EEXIST;
		assert(sysfs_fw_count < MAX_SYSFS_FILES);
		sysfs_fw_files[sysfs_fw_count++] = attr;
		return 0;
	}
	if (kobj == &dir_kobj) {
		sysfs_conf_file = attr;
		return 0;
	}
	return -EINVAL;
}

static int bus_register_notifier(struct bus_type *bus, struct notifier_block *nb)
{
	(void)bus; (void)nb;
	return 0;
}
static int bus_unregister_notifier(struct bus_type *bus, struct notifier_block *nb)
{
	(void)bus; (void)nb;
	return 0;
}

static int call_usermodehelper(const char *path, char **argv, char **envp, int wait)
{
	(void)path; (void)envp; (void)wait;
	umh_argc = 0;
	while (argv[umh_argc]) {
		assert(umh_argc < ARRAY_SIZE(umh_argv));
		snprintf(umh_argv[umh_argc], sizeof(umh_argv[0]), "%s", argv[umh_argc]);
		umh_argc++;
	}
	return 0;
}

#include "registers.h"

static resource_size_t pci_resource_len(const struct pci_dev *pdev, int bar)
{
	(void)pdev; (void)bar;
	return 16u * 1024u * 1024u;
}
static void __iomem *pci_iomap(struct pci_dev *pdev, int bar, unsigned long max)
{
	(void)bar; (void)max;
	return pdev;
}
static void pci_iounmap(struct pci_dev *pdev, void __iomem *bar)
{
	(void)pdev; (void)bar;
}
static u32 readl(const void __iomem *addr)
{
	const struct pci_dev *pdev = (const struct pci_dev *)((const u8 *)addr - GU_OPT_SUBREVISION_OFFSET);
	return pdev->subrevision;
}
static void memcpy_fromio(void *dst, const void __iomem *src, size_t count)
{
	const struct pci_dev *pdev = (const struct pci_dev *)((const u8 *)src - GU_PROM_DATA_OFFSET);
	size_t n = count < pdev->rom_size ? count : pdev->rom_size;

	memcpy(dst, pdev->rom, n);
	if (count > n)
		memset((u8 *)dst + n, 0xff, count - n);
}

#include "../../kernel/gpu_unlock/recipes.c"
#include "../../kernel/gpu_unlock/overrides.c"

/* Synthetic ROM fixture supporting ECC, power, GPC offset, and P8 overrides. */
struct rom_fixture {
	u8 rom[0x2400];
	u8 version[5];
	u32 ecc_off, power_off, gpc_off, p8_off, npds_checksum_off;
};

static void put16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v)
{
	p[0] = (u8)v; p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static u32 get32(const u8 *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u8 sum_bytes(const u8 *p, size_t n)
{
	u8 s = 0;
	for (size_t i = 0; i < n; i++)
		s += p[i];
	return s;
}

static void build_rom(struct rom_fixture *f, u8 ver_tag)
{
	u32 bit = 0x50, pcir = 0x20;
	u32 b_off = 0x100, i_off = 0x110, p_off = 0x160, c_off = 0x1a0;
	u32 npds = 0x400, perf = 0x500, power = 0x800, clocks = 0xc00, progs = 0xd00;
	u8 *t;

	memset(f, 0, sizeof(*f));
	f->version[0] = 0x92;
	f->version[1] = 0x00;
	f->version[2] = 0x66;
	f->version[3] = 0x00;
	f->version[4] = ver_tag;

	/* Legacy PCI image: 0x0000..0x03ff */
	put16(f->rom, 0xaa55);
	put16(f->rom + 0x18, pcir);
	memcpy(f->rom + pcir, "PCIR", 4);
	put16(f->rom + pcir + 4, 0x10de);
	put16(f->rom + pcir + 10, 0x18);
	put16(f->rom + pcir + 0x10, 2); /* 1024 bytes */
	f->rom[pcir + 0x14] = 0;
	f->rom[pcir + 0x15] = 0;

	/* BIT header with 4 tokens: 'B', 'i', 'P', 'C' */
	put16(f->rom + bit, 0xb8ff);
	memcpy(f->rom + bit + 2, "BIT", 4);
	put16(f->rom + bit + 6, 0x100);
	f->rom[bit + 8] = 12;
	f->rom[bit + 9] = 6;
	f->rom[bit + 10] = 4;
	f->rom[bit + 11] = (u8)(0 - sum_bytes(f->rom + bit, 11));

	t = f->rom + bit + 12;
	t[0] = 'B'; t[1] = 2; put16(t + 2, 5); put16(t + 4, b_off);
	t += 6;
	t[0] = 'i'; t[1] = 2; put16(t + 2, 0x44); put16(t + 4, i_off);
	t += 6;
	t[0] = 'P'; t[1] = 2; put16(t + 2, 0x30); put16(t + 4, p_off);
	t += 6;
	t[0] = 'C'; t[1] = 2; put16(t + 2, 0x10); put16(t + 4, c_off);

	/* 'B' version bytes (stored little-endian in bytes 0..3, OEM in byte 4) */
	f->rom[b_off + 0] = f->version[3];
	f->rom[b_off + 1] = f->version[2];
	f->rom[b_off + 2] = f->version[1];
	f->rom[b_off + 3] = f->version[0];
	f->rom[b_off + 4] = f->version[4];

	/* 'i' ECC SKU byte cleared */
	f->ecc_off = i_off + 0x43;
	f->rom[f->ecc_off] = 0x00;

	/* 'P' and 'C' pointers (adjust == 0 since ext == base == 0x400) */
	put32(f->rom + p_off + 0, perf);
	put32(f->rom + p_off + 0x2c, power);
	put32(f->rom + c_off + 8, clocks);
	put32(f->rom + c_off + 12, progs);
	f->rom[0x3ff] = (u8)(0 - sum_bytes(f->rom, 0x3ff));

	/* NPDS extended image: 0x0400..0x23ff */
	put16(f->rom + npds, 0x4e56);
	put16(f->rom + npds + 0x18, pcir);
	memcpy(f->rom + npds + pcir, "NPDS", 4);
	put16(f->rom + npds + pcir + 10, 0x18);
	put16(f->rom + npds + pcir + 0x10, 16); /* 8192 bytes */
	f->rom[npds + pcir + 0x14] = 0xe0;
	f->rom[npds + pcir + 0x15] = 0x80;

	/* Performance table 0x60: empty slot 0 + factory P0 at slot 1 */
	f->rom[perf + 0] = 0x60;
	f->rom[perf + 1] = 10;
	f->rom[perf + 2] = 5;
	f->rom[perf + 3] = 2;
	f->rom[perf + 4] = 6;
	f->rom[perf + 5] = 10;
	f->p8_off = perf + 10;
	f->rom[f->p8_off] = 0xff;
	memcpy(f->rom + perf + 10 + 65, "\x0f\x08\x03\x00\x00", 5);
	for (u32 d = 0; d < 10; d++)
		put32(f->rom + perf + 10 + 65 + 5 + d * 6 + 2, 500 | (1500u << 14));

	/* Power policy table 0x30: TGP row 0 with 150W min / 250W rated / 250W max */
	f->rom[power + 0] = 0x30;
	f->rom[power + 1] = 0x2c;
	f->rom[power + 2] = 0x43;
	f->rom[power + 3] = 1;
	f->rom[power + 10] = 0;
	f->rom[power + 0x2c + 0] = 1;
	f->power_off = power + 0x2c + 2;
	put32(f->rom + f->power_off + 0, 150000);
	put32(f->rom + f->power_off + 4, 250000);
	put32(f->rom + f->power_off + 8, 250000);

	/* Clock domains 0x35 + clock programs 0x35 */
	memcpy(f->rom + clocks, "\x35\x09\x0b\x0a\x03", 5);
	f->rom[clocks + 9 + 0] = 1;
	f->rom[clocks + 9 + 1] = 0;
	f->rom[clocks + 9 + 2] = 0;
	f->gpc_off = clocks + 9 + 3;
	f->rom[progs + 0] = 0x35;
	f->rom[progs + 1] = 11;
	f->rom[progs + 2] = 13;
	f->rom[progs + 3] = 1;
	memcpy(f->rom + progs + 4, "\x03\x04\x02\x01\x02\x01", 6);
	f->rom[progs + 11] = 0x81;

	f->npds_checksum_off = 0x23ff;
	f->rom[f->npds_checksum_off] = (u8)(0 - sum_bytes(f->rom + npds, 0x1fff));
}

/* Clone of NVIDIA's pci_str_to_bdf() from kernel-open/nvidia/os-registry.c. */
static bool nvidia_parse_bdf(const char *str, u32 *domain, u32 *bus, u32 *slot, u32 *func)
{
	char copy[64], *s = copy, *token, *end;
	unsigned long a, b, c;

	if (strlen(str) >= sizeof(copy) || !strlen(str))
		return false;
	strcpy(copy, str);
	token = strsep(&s, ".");
	if (!token)
		return false;
	if (s) {
		if (!(s[0] >= '0' && s[0] <= '7') || strlen(s) != 1)
			return false;
		*func = (u32)(s[0] - '0');
	} else {
		*func = 0;
	}
	a = strtoul(token, &end, 16);
	if (!end || *end != ':' || end[1] == '\0')
		return false;
	token = end;
	b = strtoul(token + 1, &end, 16);
	if (!end)
		return false;
	if (*end != '\0') {
		if (*end != ':' || end[1] == '\0')
			return false;
		token = end;
		c = strtoul(token + 1, &end, 16);
		if ((c == 0 && token + 1 == end) || *end != '\0')
			return false;
		*domain = (u32)a;
		*bus = (u32)b;
		*slot = (u32)c;
	} else {
		*domain = 0;
		*bus = (u32)a;
		*slot = (u32)b;
	}
	return true;
}

static const struct bin_attribute *find_fw_file(const char *name)
{
	for (size_t i = 0; i < sysfs_fw_count; i++)
		if (!strcmp(sysfs_fw_files[i]->attr.name, name))
			return sysfs_fw_files[i];
	return NULL;
}

static void reset_state(void)
{
	gu_overrides_remove();
	sysfs_fw_count = 0;
	sysfs_conf_file = NULL;
	umh_argc = 0;
}

/* Extract the NVreg_RegistryBinaryFilePerDevice value from nvidia.conf and
 * validate every token the way NVIDIA's probe parser does. */
static size_t validate_config(const struct pci_dev *devs, size_t ndevs,
			      size_t *slots_per_dev, struct rom_fixture *roms)
{
	static const char prefix[] = "options nvidia NVreg_RegistryBinaryFilePerDevice=\"";
	char buf[4096], *p, *tok;
	size_t plen = sizeof(prefix) - 1, vlen;
	int cur = -1;

	assert(sysfs_conf_file != NULL);
	assert(sysfs_conf_file->size > plen + 2);
	assert(sysfs_conf_file->size < sizeof(buf));
	memcpy(buf, sysfs_conf_file->private, sysfs_conf_file->size);
	buf[sysfs_conf_file->size] = '\0';

	assert(!strncmp(buf, prefix, plen));
	assert(buf[sysfs_conf_file->size - 2] == '"');
	assert(buf[sysfs_conf_file->size - 1] == '\n');

	vlen = sysfs_conf_file->size - plen - 2;
	buf[plen + vlen] = '\0';
	p = buf + plen;
	/* Never emit a redundant trailing semicolon. */
	assert(vlen > 0 && p[vlen - 1] != ';');

	for (size_t i = 0; i < ndevs; i++)
		slots_per_dev[i] = 0;

	while ((tok = strsep(&p, ";")) != NULL) {
		char *k = strsep(&tok, "=");
		char *v = strsep(&tok, "=");

		assert(k && *k && v && *v && strsep(&tok, "=") == NULL);
		if (!strcmp(k, "pci")) {
			u32 d, b, s, fn;
			assert(nvidia_parse_bdf(v, &d, &b, &s, &fn));
			cur = -1;
			for (size_t i = 0; i < ndevs; i++) {
				if (devs[i].bus->domain == d &&
				    devs[i].bus->number == b &&
				    PCI_SLOT(devs[i].devfn) == s &&
				    PCI_FUNC(devs[i].devfn) == fn) {
					cur = (int)i;
					break;
				}
			}
			assert(cur >= 0);
		} else {
			char expected_key[16];
			const struct bin_attribute *attr;
			const u8 *rec;

			assert(cur >= 0);
			snprintf(expected_key, sizeof(expected_key), "romOverride%02X",
				 (unsigned int)slots_per_dev[cur]);
			assert(!strcmp(k, expected_key));
			assert(!strncmp(v, "gu/", 3));
			attr = find_fw_file(v + 3);
			assert(attr != NULL && attr->size >= 10);
			rec = attr->private;
			assert(attr->size == (size_t)rec[9] + 10);
			if (roms) {
				u32 off = get32(rec + 5);
				assert(!memcmp(rec, roms[cur].version, 5));
				assert(off + rec[9] <= sizeof(roms[cur].rom));
				memcpy(roms[cur].rom + off, rec + 10, rec[9]);
			}
			slots_per_dev[cur]++;
		}
	}
	return vlen;
}

static void init_dev(struct pci_dev *pdev, struct pci_bus *bus,
		     u32 domain, u32 busno, u32 slot, u32 func,
		     const struct rom_fixture *rom)
{
	memset(pdev, 0, sizeof(*pdev));
	bus->domain = domain;
	bus->number = busno;
	pdev->bus = bus;
	pdev->devfn = PCI_DEVFN(slot, func);
	snprintf(pdev->name, sizeof(pdev->name), "%04x:%02x:%02x.%u",
		 domain, busno, slot, func);
	pdev->rom = rom->rom;
	pdev->rom_size = sizeof(rom->rom);
	pdev->subrevision = 1;
}

static bool card_emits_overrides(const struct gu_card *card)
{
	const struct gu_rom_recipe *r = &card->family->rom;
	return r->ecc || r->p8_min_mhz || r->gpc_offset_mhz ||
	       card->power_min_mw || card->power_max_mw;
}

static void test_dedup_and_checksums(void)
{
	struct rom_fixture orig[2], applied[2];
	struct pci_bus buses[2];
	struct pci_dev devs[2];
	size_t slots[2];
	const struct gu_card *cmp10 = gu_card_find(0x2082);
	const struct gu_card *cmp8 = gu_card_find(0x20c2);
	const struct gu_card *a100 = gu_card_find(0x20b5);

	assert(cmp10 && cmp8 && a100);

	/* Two identical CMP 170HX 10GB cards: 5 slots each (1 deduplicated checksum),
	 * and only 5 sysfs files shared between both cards. */
	build_rom(&orig[0], 2);
	orig[1] = orig[0];
	applied[0] = orig[0];
	applied[1] = orig[1];
	init_dev(&devs[0], &buses[0], 0, 0xc4, 0, 0, &orig[0]);
	init_dev(&devs[1], &buses[1], 0, 0xc5, 0, 0, &orig[1]);
	for (size_t i = 0; i < 2; i++) {
		struct gu_device d = { .pdev = &devs[i], .recipe = cmp10 };
		assert(!gu_overrides_capture(&d));
	}
	assert(!gu_overrides_publish());
	assert(sysfs_fw_count == 5);
	validate_config(devs, 2, slots, applied);
	assert(slots[0] == 5 && slots[1] == 5);
	for (size_t i = 0; i < 2; i++) {
		assert(applied[i].rom[applied[i].ecc_off] & 1);
		assert(get32(applied[i].rom + applied[i].power_off + 8) == 300000);
		assert(!memcmp(applied[i].rom + applied[i].gpc_off, "\x18\xfc\xe8\x03", 4));
		assert(applied[i].rom[applied[i].p8_off] == 7);
		assert(sum_bytes(applied[i].rom + 0x400, 0x2000) == 0);
	}
	reset_state();

	/* CMP 170HX 8GB and A100 80GB: 4 slots each, valid final checksum. */
	const struct gu_card *four_slot[] = { cmp8, a100 };
	for (size_t i = 0; i < ARRAY_SIZE(four_slot); i++) {
		struct gu_device d;
		build_rom(&orig[0], 3);
		applied[0] = orig[0];
		init_dev(&devs[0], &buses[0], 0, 0xc4, 0, 0, &orig[0]);
		d = (struct gu_device){ .pdev = &devs[0], .recipe = four_slot[i] };
		assert(!gu_overrides_capture(&d));
		assert(!gu_overrides_publish());
		assert(sysfs_fw_count == 4);
		validate_config(devs, 1, slots, applied);
		assert(slots[0] == 4);
		assert(sum_bytes(applied[0].rom + 0x400, 0x2000) == 0);
		reset_state();
	}
}

static void test_bdf_and_procfs(void)
{
	struct rom_fixture roms[4];
	struct pci_bus buses[4];
	struct pci_dev devs[4];
	size_t slots[4];
	const struct gu_card *cmp10 = gu_card_find(0x2082);
	struct module mod = { .state = MODULE_STATE_COMING };
	struct device_driver drv = { .name = "nvidia", .owner = &mod };
	const u32 addrs[4][4] = {
		{ 0,      0xc4, 0x00, 0 }, /* pci=c4:0 */
		{ 0,      0x01, 0x1f, 2 }, /* pci=1:1f.2 */
		{ 0x0001, 0xc4, 0x00, 0 }, /* pci=1:c4:0 */
		{ 0xffff, 0xff, 0x1f, 7 }, /* pci=ffff:ff:1f.7 */
	};

	for (size_t i = 0; i < 4; i++) {
		struct gu_device d;
		build_rom(&roms[i], 2);
		init_dev(&devs[i], &buses[i], addrs[i][0], addrs[i][1], addrs[i][2], addrs[i][3], &roms[i]);
		d = (struct gu_device){ .pdev = &devs[i], .recipe = cmp10 };
		assert(!gu_overrides_capture(&d));
	}
	assert(!gu_overrides_publish());
	validate_config(devs, 4, slots, NULL);
	assert(strstr(sysfs_conf_file->private, "pci=c4:0;") != NULL);
	assert(strstr(sysfs_conf_file->private, ";pci=1:1f.2;") != NULL);
	assert(strstr(sysfs_conf_file->private, ";pci=1:c4:0;") != NULL);
	assert(strstr(sysfs_conf_file->private, ";pci=ffff:ff:1f.7;") != NULL);

	/* Verify procfs notifier passes <bdf> and every <NN>=<dedup-name> pair. */
	legacy_overrides = true;
	devs[2].dev.driver = &drv;
	assert(override_nb.notifier_call(&override_nb, BUS_NOTIFY_BOUND_DRIVER, &devs[2].dev) == NOTIFY_OK);
	assert(umh_argc == 7);
	assert(!strcmp(umh_argv[0], "/usr/lib/gpu-unlock/apply-procfs-override"));
	assert(!strcmp(umh_argv[1], "0001:c4:00.0"));
	assert(!strcmp(umh_argv[2], "00=0"));
	assert(!strcmp(umh_argv[3], "01=1"));
	assert(!strcmp(umh_argv[4], "02=2"));
	assert(!strcmp(umh_argv[5], "03=3"));
	assert(!strcmp(umh_argv[6], "04=4"));
	legacy_overrides = false;
	reset_state();
}

static size_t measure_rig(const struct gu_card *const rig[8], bool unique_roms, bool full_bdf)
{
	struct rom_fixture roms[8], applied[8];
	struct pci_bus buses[8];
	struct pci_dev devs[8];
	size_t slots[8], vlen;

	for (size_t i = 0; i < 8; i++) {
		struct gu_device d;
		u32 domain = full_bdf ? 0xffff : 0;
		u32 func = full_bdf ? 7 : 0;

		build_rom(&roms[i], unique_roms ? (u8)(i + 1) : 1);
		applied[i] = roms[i];
		init_dev(&devs[i], &buses[i], domain, (u32)(0xf8 + i), 0x1f, func, &roms[i]);
		d = (struct gu_device){ .pdev = &devs[i], .recipe = rig[i] };
		assert(!gu_overrides_capture(&d));
	}
	assert(!gu_overrides_publish());
	vlen = validate_config(devs, 8, slots, applied);
	for (size_t i = 0; i < 8; i++) {
		assert(slots[i] > 0);
		assert(sum_bytes(applied[i].rom + 0x400, 0x2000) == 0);
	}
	reset_state();
	return vlen;
}

static void test_eight_card_budget(void)
{
	const struct gu_card *profiles[64];
	size_t nprofiles = 0, worst_homog = 0, worst_hetero = 0, worst_full = 0;
	const struct gu_card *heaviest = NULL;
	size_t heaviest_len = 0;

	/* Collect every distinct ROM-override profile defined in recipes.c. */
	for (size_t i = 0; i < ARRAY_SIZE(cards); i++) {
		bool seen = false;
		if (!card_emits_overrides(&cards[i]))
			continue;
		for (size_t j = 0; j < nprofiles; j++) {
			if (profiles[j]->family == cards[i].family &&
			    profiles[j]->power_min_mw == cards[i].power_min_mw &&
			    profiles[j]->power_max_mw == cards[i].power_max_mw) {
				seen = true;
				break;
			}
		}
		if (!seen) {
			assert(nprofiles < ARRAY_SIZE(profiles));
			profiles[nprofiles++] = &cards[i];
		}
	}
	assert(nprofiles >= 4);

	/* Every supported card profile must fit 8 cards under Linux's 1024-byte
	 * param_set_charp() ceiling, both homogeneous and with 8 distinct VBIOSes. */
	for (size_t i = 0; i < nprofiles; i++) {
		const struct gu_card *rig[8];
		size_t homog, hetero, full;

		for (size_t k = 0; k < 8; k++)
			rig[k] = profiles[i];
		homog = measure_rig(rig, false, false);
		hetero = measure_rig(rig, true, false);
		full = measure_rig(rig, true, true);
		assert(homog <= 1024);
		assert(hetero <= 1024);
		assert(full <= 1024);
		if (homog > worst_homog)
			worst_homog = homog;
		if (hetero > worst_hetero) {
			worst_hetero = hetero;
			heaviest = profiles[i];
			heaviest_len = hetero;
		}
		if (full > worst_full)
			worst_full = full;
	}

	/* Mixed 8-card rig cycling through all distinct override profiles + worst. */
	{
		const struct gu_card *mixed[8];
		size_t mixed_len;

		for (size_t k = 0; k < 8; k++)
			mixed[k] = k < nprofiles ? profiles[k] : heaviest;
		mixed_len = measure_rig(mixed, true, false);
		assert(mixed_len <= 1024);
		assert(measure_rig(mixed, true, true) <= 1024);
		printf("VBIOS override budget (8 cards, <= 1024 B): "
		       "profiles=%zu homog=%zu hetero=%zu full_bdf=%zu mixed=%zu (heaviest=%#x:%zu)\n",
		       nprofiles, worst_homog, worst_hetero, worst_full, mixed_len,
		       heaviest->device, heaviest_len);
	}
}

int main(void)
{
	test_dedup_and_checksums();
	test_bdf_and_procfs();
	test_eight_card_budget();
	return 0;
}
