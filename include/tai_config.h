/*
 * Vita Link installer: taiHEN config.txt inspection and editing.
 *
 * The README's manual install step is the riskiest part of setting Vita Link up:
 * the user edits ur0:tai/config.txt by hand inside a kernel-plugin configuration
 * while the console is one bad line away from not booting. This module is the
 * part of a guided installer that must be provably safe, so it does no I/O at
 * all: it reads a buffer, reports what it found, plans an idempotent change,
 * applies it and verifies that nothing else was lost. A VPK front end only has
 * to read the file, show the plan, write a backup and call these functions.
 *
 * GPL-3.0 (part of the vitastream-vitalink fork).
 */
#ifndef TAI_CONFIG_H
#define TAI_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#define TAI_CONFIG_MAX_SIZE	65536u
#define TAI_CONFIG_MAX_LINES	1024
#define TAI_CONFIG_MAX_CHANGES	64
#define TAI_CONFIG_PATH_MAX	192

/* Known streaming plugins. Only one of them may be an active entry. */
enum tai_plugin {
	TAI_PLUGIN_NONE = -1,
	TAI_PLUGIN_VITALINK = 0,	/* vitastream_vitalink.skprx: this fork */
	TAI_PLUGIN_VITASTREAM = 1,	/* stock vitastream: no input interface */
	TAI_PLUGIN_UDCD_UVC = 2,	/* the original udcd_uvc plugin */
	TAI_PLUGIN_COUNT = 3,
};

enum tai_line_kind {
	TAI_LINE_BLANK = 0,
	TAI_LINE_COMMENT,
	TAI_LINE_SECTION,	/* *KERNEL, *MAIN, ... */
	TAI_LINE_ENTRY,		/* an active plugin line */
	TAI_LINE_OTHER,		/* an assignment or anything we do not touch */
};

struct tai_line {
	uint32_t offset;	/* content bytes in the source buffer, no CR/LF */
	uint32_t length;
	uint8_t kind;
	uint8_t crlf;
	uint8_t has_newline;
	int8_t plugin;		/* enum tai_plugin, also set for commented entries */
};

struct tai_config {
	const char *text;
	size_t length;
	int line_count;
	struct tai_line line[TAI_CONFIG_MAX_LINES];
};

struct tai_config_info {
	int line_count;
	int kernel_section;		/* a *KERNEL section exists */
	int vitalink_active;		/* active vitastream_vitalink entries */
	int vitalink_under_kernel;	/* ... and inside *KERNEL */
	int conflicts_active;		/* active vitastream / udcd_uvc entries */
	int conflicts_disabled;		/* entries already commented out */
};

/* An active conflicting entry that the plan would comment out. */
struct tai_change {
	int line;
	uint32_t offset, length;
};

struct tai_plan {
	int count;
	int already_installed;		/* our entry is already active under *KERNEL */
	int needs_kernel_section;	/* the file has no *KERNEL section to insert into */
	int insert_after;		/* source line to insert after, or -1 to append */
	struct tai_change change[TAI_CONFIG_MAX_CHANGES];
};

/* Reads the buffer into line records. 0, or -1 bad arguments, -2 too large,
 * -3 NUL byte inside, -4 too many lines. */
int tai_config_load(const char *text, size_t length, struct tai_config *config);

void tai_config_inspect(const struct tai_config *config, struct tai_config_info *info);

/* Decides what to change. 0 (see the plan fields), or -1 bad arguments,
 * -2 plugin path too long, -3 too many conflicts to change at once. */
int tai_config_plan(const struct tai_config *config, const char *plugin_path, struct tai_plan *plan);

/* Writes the edited file. Untouched lines are copied byte for byte, including
 * their CR/LF ending. *out_length excludes the terminating NUL. 0, or -1 bad
 * arguments, -2 output buffer too small. */
int tai_config_apply(const struct tai_config *config, const struct tai_plan *plan, const char *plugin_path,
		     char *out, size_t capacity, size_t *out_length);

/* Human-readable +/- lines for the confirmation screen. Same return values. */
int tai_config_diff(const struct tai_config *config, const struct tai_plan *plan, const char *plugin_path,
		    char *out, size_t capacity, size_t *out_length);

/* Checks an edited file before it is written over config.txt: exactly one active
 * vitastream_vitalink entry under *KERNEL, no active conflicts, and every other
 * non-blank line of the original still present in order.
 * 0, or -1 bad arguments, -2 no plugin entry, -3 conflicts remain,
 * -4 a line of the original was lost, -5 the edited file cannot be parsed,
 * -6 the plugin entry is not at plugin_path. */
int tai_config_verify(const struct tai_config *before, const char *after_text, size_t after_length,
		      const char *plugin_path);

/* FNV-1a 64 of a whole file, for the installer's backup manifest. */
uint64_t tai_config_checksum(const char *text, size_t length);

const char *tai_plugin_name(int plugin);

#endif
