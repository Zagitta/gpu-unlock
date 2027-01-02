// SPDX-License-Identifier: GPL-2.0-only
/* Host-side checks for the pure parser/layout/payload units. The same
 * sources build with and without __KERNEL__; these tests exercise the
 * firmware format validation without a GPU. Run with `make check`. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gfw_eval.h"
#include "layout_610.h"
#include "payload.h"
#include "prep_610.h"
#include "recipes.h"
#include "vbios_610.h"

static int failures, checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static void put16(u8 *p, u16 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
	unsigned int i;

	for (i = 0; i < 4; i++)
		p[i] = (u8)(v >> (8 * i));
}

static void put64(u8 *p, u64 v)
{
	unsigned int i;

	for (i = 0; i < 8; i++)
		p[i] = (u8)(v >> (8 * i));
}

static u32 get32(const u8 *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
	       ((u32)p[3] << 24);
}

static u64 get64(const u8 *p)
{
	return (u64)get32(p) | ((u64)get32(p + 4) << 32);
}

static void test_fuse_version(void)
{
	CHECK(gpu_unlock_fuse_version(0) == 0);
	CHECK(gpu_unlock_fuse_version(1) == 1);
	CHECK(gpu_unlock_fuse_version(2) == 2);
	CHECK(gpu_unlock_fuse_version(3) == 2);
	CHECK(gpu_unlock_fuse_version(4) == 3);
	CHECK(gpu_unlock_fuse_version(0xffff) == 16);
	CHECK(gpu_unlock_fuse_version(0xffff0000u) == 0);
}

static void test_booter_patch(void)
{
	u8 image[256], sigs[32];
	struct gpu_unlock_booter_hdr hdr;

	memset(image, 0xcc, sizeof(image));
	for (int i = 0; i < (int)sizeof(sigs); i++)
		sigs[i] = (u8)i;
	memset(&hdr, 0, sizeof(hdr));
	hdr.num_apps = 1;
	hdr.num_sigs = 2;
	hdr.sig_bytes = 32;
	hdr.patch_loc = 100;

	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs,
				      sizeof(sigs), 0) == 0);
	CHECK(!memcmp(image + 100, sigs + 16, 16));
	CHECK(image[99] == 0xcc && image[116] == 0xcc);
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs,
				      sizeof(sigs), 1) == 0);
	CHECK(!memcmp(image + 100, sigs, 16));
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs,
				      sizeof(sigs), 2) == -ERANGE);
	CHECK(gpu_unlock_booter_patch(image, 100, &hdr, sigs,
				      sizeof(sigs), 0) == -EINVAL);
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs,
				      31, 0) == -EINVAL);
	hdr.num_apps = 2;
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs,
				      sizeof(sigs), 0) == -EINVAL);
	hdr.num_apps = 1;
	hdr.num_sigs = 1;
	hdr.sig_bytes = 16;
	hdr.patch_loc = 240;
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs, 16,
				      5) == 0);
	CHECK(!memcmp(image + 240, sigs, 16));
	hdr.patch_loc = 250;
	CHECK(gpu_unlock_booter_patch(image, sizeof(image), &hdr, sigs, 16,
				      0) == -EINVAL);
	CHECK(gpu_unlock_booter_patch(NULL, sizeof(image), &hdr, sigs, 16,
				      0) == -EINVAL);
}

static void make_elf(u8 *buf, size_t size)
{
	const char names[] = "\0.fwimage\0.shstrtab\0";

	memset(buf, 0, size);
	buf[0] = 0x7f;
	buf[1] = 'E';
	buf[2] = 'L';
	buf[3] = 'F';
	buf[4] = 2;	/* ELFCLASS64 */
	buf[5] = 1;	/* little endian */
	buf[6] = 1;
	put32(buf + 20, 1);
	put16(buf + 52, 64);
	put64(buf + 40, 64);	/* section headers after ehdr */
	put16(buf + 58, 64);
	put16(buf + 60, 3);
	put16(buf + 62, 2);	/* .shstrtab */
	/* section 1: .fwimage at data 400, size 123 */
	put32(buf + 64 + 64 + 0, 1);
	put64(buf + 64 + 64 + 24, 400);
	put64(buf + 64 + 64 + 32, 123);
	/* section 2: .shstrtab at 256 */
	put32(buf + 128 + 64 + 0, 10);
	put64(buf + 128 + 64 + 24, 256);
	put64(buf + 128 + 64 + 32, sizeof(names) - 1);
	memcpy(buf + 256, names, sizeof(names) - 1);
}

static void test_elf_section(void)
{
	u8 elf[1024];
	struct gpu_unlock_span span = { 0 };

	make_elf(elf, sizeof(elf));
	CHECK(gpu_unlock_elf_section(elf, sizeof(elf), ".fwimage", &span) == 0);
	CHECK(span.offset == 400 && span.size == 123);
	CHECK(gpu_unlock_elf_section(elf, sizeof(elf), ".missing", &span) == -ENOENT);
	CHECK(gpu_unlock_elf_section(elf, 100, ".fwimage", &span) == -EINVAL);
	CHECK(gpu_unlock_elf_section(NULL, sizeof(elf), ".fwimage", &span) == -EINVAL);
	elf[4] = 1;
	CHECK(gpu_unlock_elf_section(elf, sizeof(elf), ".fwimage", &span) == -EINVAL);
	elf[4] = 2;
	/* duplicate section name */
	put32(elf + 64 + 0, 1);
	put64(elf + 64 + 24, 400);
	put64(elf + 64 + 32, 123);
	CHECK(gpu_unlock_elf_section(elf, sizeof(elf), ".fwimage", &span) == -EINVAL);
}

static void test_radix(void)
{
	struct gpu_unlock_radix_plan plan;
	u8 page[GU_RADIX_PAGE];
	u64 children[2] = { 0x100000, 0x102000 };

	CHECK(gpu_unlock_radix_plan(4096, &plan) == 0);
	CHECK(plan.pages[0] == 1 && plan.pages[1] == 1 && plan.pages[2] == 1 &&
	      plan.pages[3] == 1);
	CHECK(plan.table_pages == 3 && plan.table_bytes == 3 * 4096 &&
	      plan.data_bytes == 4096);
	CHECK(gpu_unlock_radix_plan(1 << 20, &plan) == 0);
	CHECK(plan.pages[3] == 256 && plan.pages[2] == 1 && plan.pages[1] == 1 &&
	      plan.pages[0] == 1);
	CHECK(gpu_unlock_radix_plan(0, &plan) == -EINVAL);
	CHECK(gpu_unlock_radix_plan(~0ull, &plan) == -EOVERFLOW);
	CHECK(gpu_unlock_radix_plan(1ull << 40, &plan) == -ERANGE);

	CHECK(gpu_unlock_radix_page(page, children, 2) == 0);
	CHECK(get64(page) == 0x100000 && get64(page + 8) == 0x102000);
	CHECK(get64(page + 16) == 0);
	children[1] |= 0xfff;
	CHECK(gpu_unlock_radix_page(page, children, 2) == -EINVAL);
	CHECK(gpu_unlock_radix_page(page, children, 0) == -EINVAL);
	CHECK(gpu_unlock_radix_page(page, children, GU_RADIX_PAGE / 8 + 1) == -EINVAL);
}

static void make_boot_desc_v5(u8 *d, u32 image_size)
{
	memset(d, 0, 84);
	put32(d + 4 * 0, 5);
	put32(d + 4 * 1, 0);
	put32(d + 4 * 2, 16);
	put32(d + 4 * 3, 0);
	put32(d + 4 * 4, 16);
	put32(d + 4 * 8, 0);
	put32(d + 4 * 9, 16);
	put32(d + 4 * 10, 0);
	put32(d + 4 * 11, 16);
	put32(d + 4 * 12, 0);
	put32(d + 4 * 13, 16);
	put32(d + 56, 1);
	put32(d + 76, image_size);
}

static void test_boot_desc(void)
{
	u8 d[84];
	u8 v4[76];
	struct gpu_unlock_boot_desc out;

	make_boot_desc_v5(d, 0x4000);
	CHECK(gpu_unlock_boot_desc_parse(d, sizeof(d), 0x4000, &out) == 0);
	CHECK(out.image_size == 0x4000 && out.code_offset == 0 &&
	      out.data_offset == 0 && out.manifest_offset == 0);
	CHECK(gpu_unlock_boot_desc_parse(d, sizeof(d), 0x8000, &out) == -EINVAL);
	CHECK(gpu_unlock_boot_desc_parse(d, 83, 0x4000, &out) == -EINVAL);
	put32(d + 4 * 2, 0);
	CHECK(gpu_unlock_boot_desc_parse(d, sizeof(d), 0x4000, &out) == -ERANGE);
	put32(d + 4 * 2, 16);
	put32(d + 4 * 6, 1);
	CHECK(gpu_unlock_boot_desc_parse(d, sizeof(d), 0x4000, &out) == -EOPNOTSUPP);
	put32(d + 4 * 6, 0);
	put32(d + 4 * 0, 6);
	CHECK(gpu_unlock_boot_desc_parse(d, sizeof(d), 0x4000, &out) == -EINVAL);

	memset(v4, 0, sizeof(v4));
	put32(v4 + 4 * 0, 4);
	put32(v4 + 4 * 2, 1160);
	put32(v4 + 4 * 3, 1160);
	put32(v4 + 4 * 4, 16);
	CHECK(gpu_unlock_boot_desc_parse(v4, sizeof(v4), 4096, &out) == 0);
	CHECK(out.data_offset == 1160 && out.image_size == 4096 &&
	      out.code_offset == 0 && out.manifest_offset == 0);
	CHECK(gpu_unlock_boot_desc_parse(v4, sizeof(v4), 8192, &out) == -EINVAL);
	put32(v4 + 4 * 5, 1);
	CHECK(gpu_unlock_boot_desc_parse(v4, sizeof(v4), 4096, &out) == -EINVAL);
}

static void test_layout_and_meta(void)
{
	struct gpu_unlock_layout_in in = {
		.usable_fb = 1ull << 30,
		.vga_base = (1ull << 30) - (1ull << 20),
		.mmu_lock_valid = false,
		.frts_size = 1ull << 20,
		.boot_size = 0x6000,
		.image_size = 32ull << 20,
		.nonwpr_size = 1ull << 20,
		.heap_request = 88ull << 20,
	};
	struct gpu_unlock_layout_out out = { 0 };
	u8 meta[GU_WPR_META_SIZE];
	struct gpu_unlock_wpr_args args;

	CHECK(gpu_unlock_layout(&in, &out) == 0);
	CHECK(out.nonwpr_start < out.wpr_start && out.wpr_start < out.heap_offset &&
	      out.heap_offset < out.gsp_offset && out.gsp_offset < out.boot_offset &&
	      out.boot_offset < out.frts_offset && out.frts_offset < out.wpr_end);
	CHECK(out.frts_offset + in.frts_size == out.wpr_end);
	CHECK(out.wpr_end % (128 * 1024) == 0);
	CHECK(out.heap_offset % (1ull << 20) == 0);
	CHECK(out.heap_size % (1ull << 20) == 0);
	CHECK(out.heap_offset + out.heap_size <= out.gsp_offset);
	CHECK(out.heap_size >= in.heap_request);
	CHECK(out.wpr_end <= in.usable_fb);

	in.mmu_lock_valid = true;
	in.mmu_lock_low = 512ull << 20;
	CHECK(gpu_unlock_layout(&in, &out) == 0);
	CHECK(out.reserved_top == (512ull << 20));
	CHECK(out.wpr_end == (512ull << 20));
	in.mmu_lock_valid = false;
	CHECK(gpu_unlock_layout(&in, &out) == 0);

	memset(&args, 0, sizeof(args));
	args.fb_size = in.usable_fb;
	args.vga_offset = in.vga_base;
	args.frts_size = in.frts_size;
	args.signature_dma = 0x100000;
	args.signature_size = 0xfa00;
	args.radix_dma = 0;
	args.image_size = in.image_size;
	args.boot_dma = 0x200000;
	args.boot.image_size = in.boot_size;
	CHECK(gpu_unlock_wpr_meta_pack(meta, &out, &args) == 0);
	CHECK(get64(meta + 0) == GU_WPR_META_MAGIC);
	CHECK(get64(meta + 8) == 1);
	CHECK(get64(meta + 16) == args.radix_dma);
	CHECK(get64(meta + 24) == args.image_size);
	CHECK(get64(meta + 32) == args.boot_dma);
	CHECK(get64(meta + 40) == args.boot.image_size);
	CHECK(get64(meta + 72) == args.signature_dma);
	CHECK(get64(meta + 80) == args.signature_size);
	CHECK(get64(meta + 88) == out.nonwpr_start);
	CHECK(get64(meta + 176) == args.fb_size);
	CHECK(get64(meta + 184) == args.vga_offset);
	CHECK(get64(meta + 192) == args.fb_size - args.vga_offset);
	args.radix_dma = 0x100;
	CHECK(gpu_unlock_wpr_meta_pack(meta, &out, &args) == -EINVAL);
	args.radix_dma = 0;
	args.vga_offset = args.fb_size;
	CHECK(gpu_unlock_wpr_meta_pack(meta, &out, &args) == -EINVAL);

	memset(&in, 0, sizeof(in));
	CHECK(gpu_unlock_layout(&in, &out) == -EINVAL);
	in.usable_fb = 64ull << 20;
	in.vga_base = 63ull << 20;
	in.frts_size = 1ull << 20;
	in.boot_size = 0x6000;
	in.image_size = 32ull << 20;
	in.nonwpr_size = 1ull << 20;
	in.heap_request = 88ull << 20;
	CHECK(gpu_unlock_layout(&in, &out) == -ERANGE);
	CHECK(gpu_unlock_dma_cmd(false, false) == 0x600);
	CHECK(gpu_unlock_dma_cmd(true, false) == 0x610);
	CHECK(gpu_unlock_dma_cmd(true, true) == 0x614);
}

static void test_gfw(void)
{
	struct gpu_unlock_gfw_sample s = {
		.config_ok = true, .plm = 1, .boot = 0xff, .cpuctl = 0x10,
	};

	CHECK(gpu_unlock_gfw_assess(&s) == 0);
	s.cpuctl = 0;
	CHECK(gpu_unlock_gfw_assess(&s) == -EAGAIN);
	s.cpuctl = 0x10;
	s.plm = 0;
	CHECK(gpu_unlock_gfw_assess(&s) == -EAGAIN);
	s.plm = 1;
	s.boot = 0xfe;
	CHECK(gpu_unlock_gfw_assess(&s) == -EAGAIN);
	s.boot = 0xffffffffu;
	CHECK(gpu_unlock_gfw_assess(&s) == -ENODEV);
	s.boot = 0xff;
	s.config_ok = false;
	CHECK(gpu_unlock_gfw_assess(&s) == -ENODEV);
	CHECK(gpu_unlock_gfw_assess(NULL) == -ENODEV);

	CHECK(gpu_unlock_command_restore(0x0006, 0x0001) == 0x0007);
	CHECK(gpu_unlock_command_restore(0x0006, 0x0003) == 0x0007);
	CHECK(gpu_unlock_command_restore(0x0002, 0x0015) == 0x0013);
	CHECK(gpu_unlock_pmcsr_d0(0x0000));
	CHECK(gpu_unlock_pmcsr_d0(0x0008));
	CHECK(!gpu_unlock_pmcsr_d0(0x0001));
	CHECK(!gpu_unlock_pmcsr_d0(0x0003));
}

static void test_payload(void)
{
	static const struct gu_payload_slot slots[] = {
		{ 4, 8 }, { 12, 16 },
	};
	static const struct gu_payload_word words[] = {
		{ 0, 0xdeadbeef },
	};
	static const struct gu_payload payload = {
		.name = "test", .size = 20, .fill = 0x11111111,
		.slots = slots, .writes = 2, .words = words, .word_count = 1,
		.completion = GU_PAYLOAD_HALT_RESET_PLM,
	};
	static const u16 ids[] = {
		0x1e04, 0x1e81, 0x1f02, 0x2684, 0x2704, 0x2782,
		0x2803, 0x2882, 0x2204, 0x2414, 0x2480, 0x2501,
	};
	static const struct gu_reg_write no_writes[] = {
		{ 0x1000, 0x11223344 },
	};
	u8 image[20], bad[20];
	struct gu_payload broken = payload;
	const struct gu_reg_write w = { 0xaabbccdd, 0x11223344 };

	CHECK(gu_payload_check(&payload) == 0);
	CHECK(gu_payload_build(&payload, image, &w, 1) == 0);
	CHECK(get32(image + 0) == 0xdeadbeef);
	CHECK(get32(image + 4) == 0x11223344);
	CHECK(get32(image + 8) == 0xaabbccdd);
	CHECK(get32(image + 12) == 0x11111111);
	CHECK(get32(image + 16) == 0x11111111);
	CHECK(gu_payload_build(&payload, image, &w, 3) == -EINVAL);
	CHECK(gu_payload_build(&payload, NULL, &w, 1) == -EINVAL);
	broken.size = 18;
	CHECK(gu_payload_check(&broken) == -EINVAL);
	broken = payload;
	broken.slots = slots;
	broken.writes = 1;
	broken.fill = 0x0000019c;
	CHECK(gu_payload_build(&broken, bad, no_writes, 1) == 0);
	CHECK(get32(bad + 0) == 0xdeadbeef);
	CHECK(get32(bad + 12) == 0x0000019c);
	CHECK(get32(bad + 16) == 0x0000019c);
	CHECK(get32(bad + 4) == 0x11223344 && get32(bad + 8) == 0x1000);

	for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		const struct gu_card *card = gu_card_find(ids[i]);

		CHECK(card != NULL);
		if (!card)
			continue;
		CHECK(card->chip != 0 && card->family != NULL && card->family->name != NULL);
		if (!card->family)
			continue;
		CHECK(card->family->privileged.count > 0);
		CHECK(card->family->host.count > 0);
		CHECK(card->family->booter != NULL &&
		      card->family->booter->payload != NULL);
		if (card->family->booter && card->family->booter->payload)
			CHECK(gu_payload_check(card->family->booter->payload) == 0);
	}
	CHECK(gu_card_find(0xffff) == NULL);
}

static void test_fwsec(void)
{
	u32 offset = 0;
	u8 image[256];
	struct gpu_unlock_fwsec fw;

	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 0, 384, &offset) == 0 && offset == 0);
	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 2, 384, &offset) == 0 && offset == 384);
	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 1, 384, &offset) == -ERANGE);
	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 16, 384, &offset) == -EINVAL);
	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 0, 0, &offset) == -EINVAL);
	CHECK(gpu_unlock_fwsec_sig_offset(0xffff, 15, 0xffffffffu, &offset) == -EOVERFLOW);
	CHECK(gpu_unlock_fwsec_sig_offset(0x5, 0, 384, NULL) == -EINVAL);

	memset(image, 0, sizeof(image));
	memset(&fw, 0, sizeof(fw));
	fw.image_size = sizeof(image);
	fw.data_off = 0;
	fw.dmem_size = sizeof(image);
	fw.interface_off = 16;
	image[16] = 1;
	image[17] = 4;
	image[18] = 8;
	image[19] = 2;
	put32(image + 20, 4);	/* mapper entry */
	put32(image + 24, 64);
	put32(image + 28, 5);
	put32(image + 32, 0);
	put16(image + 64 + 4, 3);
	put16(image + 64 + 6, 64);
	put32(image + 64 + 8, 128);
	put32(image + 64 + 12, 44);
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0x100000) == 0);
	CHECK(get32(image + 128) == 1);
	CHECK(get32(image + 132) == 24);
	CHECK(get32(image + 148) == 2);
	CHECK(get32(image + 152) == 1);
	CHECK(get32(image + 156) == 20);
	CHECK(get32(image + 160) == 0x100);
	CHECK(get32(image + 164) == 0x100);
	CHECK(get32(image + 168) == 2);
	CHECK(get32(image + 64 + 44) == 0x15);
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0) == -EINVAL);
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0x1234) == -EINVAL);
	put16(image + 64 + 4, 2);
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0x100000) == -EOPNOTSUPP);
	put16(image + 64 + 4, 3);
	image[17] = 5;
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0x100000) == -EOPNOTSUPP);
	image[17] = 4;
	/* no mapper entry */
	put32(image + 20, 6);
	CHECK(gpu_unlock_fwsec_patch_frts(image, &fw, 0x100000) == -ENOENT);
}

static void test_vbios(void)
{
	u8 rom[512];
	struct gpu_unlock_fwsec out;

	memset(rom, 0, sizeof(rom));
	CHECK(gpu_unlock_vbios_fwsec(rom, sizeof(rom), &out) == -EINVAL);
	CHECK(gpu_unlock_vbios_fwsec(rom, 0, &out) == -EINVAL);
	CHECK(gpu_unlock_vbios_fwsec(NULL, 12, &out) == -EINVAL);
	CHECK(gpu_unlock_vbios_fwsec(rom, 1024 * 1024 + 1, &out) == -EINVAL);

	/* One valid expansion image, no BIT tokens: the parser must get past
	 * the ROM chain and report the missing FWSEC app, not reject the ROM. */
	put16(rom, 0xaa55);
	put16(rom + 0x18, 0x40);
	put32(rom + 0x40, 0x52494350);	/* PCIR */
	put16(rom + 0x40 + 0x10, 1);	/* 512-byte image */
	rom[0x40 + 0x14] = 0;		/* base image */
	rom[0x40 + 0x15] = 0x80;	/* last image */
	put16(rom + 0x40 + 0x0a, 0);
	CHECK(gpu_unlock_vbios_fwsec(rom, sizeof(rom), &out) == -ENOENT);
	rom[0x40 + 0x15] = 0;
	CHECK(gpu_unlock_vbios_fwsec(rom, sizeof(rom), &out) == -EINVAL);
}

int main(void)
{
	test_fuse_version();
	test_booter_patch();
	test_elf_section();
	test_radix();
	test_boot_desc();
	test_layout_and_meta();
	test_gfw();
	test_payload();
	test_fwsec();
	test_vbios();
	if (failures) {
		fprintf(stderr, "%d of %d checks failed\n", failures, checks);
		return 1;
	}
	printf("%d checks passed\n", checks);
	return 0;
}
