/* Vita Link installer: taiHEN config.txt inspection and editing. GPL-3.0. */
#include <stdlib.h>
#include <string.h>

#include "tai_config.h"

static const char *const plugin_suffix[TAI_PLUGIN_COUNT] = {
	"vitastream_vitalink.skprx",
	"vitastream.skprx",
	"udcd_uvc.skprx",
};

static const char *const plugin_display[TAI_PLUGIN_COUNT] = {
	"vitastream_vitalink",
	"vitastream",
	"udcd_uvc",
};

struct writer {
	char *out;
	size_t capacity;
	size_t used;
	int failed;
};

static int space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == 0x0B;
}

static int name_char(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
	       (c >= 'A' && c <= 'Z') || c == '_';
}

static char lower(char c)
{
	return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static void trim(const char *text, size_t start, size_t end,
	size_t *out_start, size_t *out_end)
{
	while (start < end && space(text[start]))
		start++;
	while (end > start && space(text[end - 1]))
		end--;
	*out_start = start;
	*out_end = end;
}

static int word_is(const char *text, size_t start, size_t end, const char *word)
{
	size_t i;
	for (i = 0; start + i < end && word[i]; i++)
		if (lower(text[start + i]) != word[i])
			return 0;
	return start + i == end && !word[i];
}

/* Recognises a plugin by the name at the end of a path such as
 * ur0:tai/vitastream.skprx, case-insensitively. */
static int detect_plugin(const char *text, size_t start, size_t end)
{
	int i;
	for (i = 0; i < TAI_PLUGIN_COUNT; i++) {
		size_t length = strlen(plugin_suffix[i]);
		size_t at, j;
		if (end - start < length)
			continue;
		at = end - length;
		for (j = 0; j < length; j++)
			if (lower(text[at + j]) != plugin_suffix[i][j])
				break;
		if (j != length)
			continue;
		if (at > start && name_char(text[at - 1]))
			continue;	/* notvitastream.skprx is not an entry we know */
		return i;
	}
	return TAI_PLUGIN_NONE;
}

static int classify(const char *text, size_t start, size_t end, int *plugin)
{
	size_t i, cut = end, s, e;

	*plugin = TAI_PLUGIN_NONE;
	if (start == end)
		return TAI_LINE_BLANK;
	/* taiHEN starts a comment at '#' or ';' anywhere on the line */
	for (i = start; i < end; i++)
		if (text[i] == '#' || text[i] == ';') {
			cut = i;
			break;
		}
	if (cut == start) {
		s = start;
		while (s < end && (text[s] == '#' || text[s] == ';' || space(text[s])))
			s++;
		*plugin = detect_plugin(text, s, end);
		return TAI_LINE_COMMENT;
	}
	trim(text, start, cut, &s, &e);
	if (s == e)
		return TAI_LINE_COMMENT;	/* whitespace, then a comment */
	if (text[s] == '*')
		return TAI_LINE_SECTION;
	if (memchr(text + s, '=', e - s))
		return TAI_LINE_OTHER;
	*plugin = detect_plugin(text, s, e);
	return (*plugin == TAI_PLUGIN_NONE) ? TAI_LINE_OTHER : TAI_LINE_ENTRY;
}

static int is_kernel_section(const struct tai_config *config, const struct tai_line *line)
{
	size_t s, e;

	trim(config->text, line->offset, (size_t)line->offset + line->length, &s, &e);
	if (s == e || config->text[s] != '*')
		return 0;
	return word_is(config->text, s + 1, e, "kernel");
}

static int is_conflict(int plugin)
{
	return plugin == TAI_PLUGIN_VITASTREAM || plugin == TAI_PLUGIN_UDCD_UVC;
}

int tai_config_load(const char *text, size_t length, struct tai_config *config)
{
	size_t position = 0, i;
	int count = 0;

	if (!text || !config)
		return -1;
	if (length > TAI_CONFIG_MAX_SIZE)
		return -2;
	for (i = 0; i < length; i++)
		if (!text[i])
			return -3;
	config->text = text;
	config->length = length;
	config->line_count = 0;

	while (position < length) {
		size_t start = position, raw_end, content_end, ts, te;
		int has_newline, crlf = 0, plugin = TAI_PLUGIN_NONE;

		if (count >= TAI_CONFIG_MAX_LINES)
			return -4;
		while (position < length && text[position] != '\n')
			position++;
		has_newline = position < length;
		raw_end = position;
		if (has_newline)
			position++;
		content_end = raw_end;
		if (content_end > start && text[content_end - 1] == '\r') {
			crlf = 1;
			content_end--;
		}
		trim(text, start, content_end, &ts, &te);
		config->line[count].offset = (uint32_t)start;
		config->line[count].length = (uint32_t)(content_end - start);
		config->line[count].kind = (uint8_t)classify(text, ts, te, &plugin);
		config->line[count].crlf = (uint8_t)crlf;
		config->line[count].has_newline = (uint8_t)has_newline;
		config->line[count].plugin = (int8_t)plugin;
		count++;
	}
	config->line_count = count;
	return 0;
}

void tai_config_inspect(const struct tai_config *config, struct tai_config_info *info)
{
	int i, in_kernel = 0;

	memset(info, 0, sizeof(*info));
	if (!config)
		return;
	info->line_count = config->line_count;
	for (i = 0; i < config->line_count; i++) {
		const struct tai_line *line = &config->line[i];

		if (line->kind == TAI_LINE_SECTION) {
			in_kernel = is_kernel_section(config, line);
			if (in_kernel)
				info->kernel_section = 1;
			continue;
		}
		if (line->plugin == TAI_PLUGIN_NONE)
			continue;
		if (line->kind == TAI_LINE_ENTRY) {
			if (line->plugin == TAI_PLUGIN_VITALINK) {
				info->vitalink_active++;
				if (in_kernel)
					info->vitalink_under_kernel = 1;
			} else {
				info->conflicts_active++;
			}
		} else if (is_conflict(line->plugin)) {
			info->conflicts_disabled++;
		}
	}
}

int tai_config_plan(const struct tai_config *config, const char *plugin_path,
	struct tai_plan *plan)
{
	struct tai_config_info info;
	int i, in_kernel = 0, kernel_header = -1, kernel_last = -1;

	if (!config || !plan || !plugin_path || !plugin_path[0])
		return -1;
	if (strlen(plugin_path) >= TAI_CONFIG_PATH_MAX)
		return -2;

	tai_config_inspect(config, &info);
	plan->count = 0;
	plan->insert_after = -1;
	plan->already_installed = info.vitalink_under_kernel ? 1 : 0;
	plan->needs_kernel_section = info.kernel_section ? 0 : 1;

	/* Conflicting entries are commented out even when our own entry is already
	 * active: two streaming plugins loaded together is the failure this exists
	 * to prevent, and the change stays idempotent either way. */
	for (i = 0; i < config->line_count; i++) {
		const struct tai_line *line = &config->line[i];

		if (line->kind == TAI_LINE_SECTION) {
			in_kernel = is_kernel_section(config, line);
			if (in_kernel)
				kernel_header = i;
			continue;
		}
		if (in_kernel && line->kind != TAI_LINE_BLANK)
			kernel_last = i;
		if (line->kind == TAI_LINE_ENTRY && is_conflict(line->plugin)) {
			if (plan->count >= TAI_CONFIG_MAX_CHANGES)
				return -3;
			plan->change[plan->count].line = i;
			plan->change[plan->count].offset = line->offset;
			plan->change[plan->count].length = line->length;
			plan->count++;
		}
	}
	if (plan->already_installed) {
		plan->insert_after = -1;	/* already there: never add a second entry */
		plan->needs_kernel_section = 0;
	} else if (plan->needs_kernel_section) {
		plan->insert_after = -1;
	} else if (kernel_last >= 0) {
		plan->insert_after = kernel_last;
	} else {
		plan->insert_after = kernel_header;	/* an empty *KERNEL section */
	}
	return 0;
}

static void put(struct writer *writer, const char *data, size_t length)
{
	if (writer->failed)
		return;
	if (length > writer->capacity || writer->used > writer->capacity - length) {
		writer->failed = 1;
		return;
	}
	memcpy(writer->out + writer->used, data, length);
	writer->used += length;
}

static void put_text(struct writer *writer, const char *text)
{
	put(writer, text, strlen(text));
}

static int change_at(const struct tai_plan *plan, int line)
{
	int i;
	for (i = 0; i < plan->count; i++)
		if (plan->change[i].line == line)
			return 1;
	return 0;
}

/* 2 = mostly CRLF, 1 = mostly LF, 0 = no line endings at all. */
static int newline_style(const struct tai_config *config)
{
	int i, crlf = 0, lf = 0;

	for (i = 0; i < config->line_count; i++) {
		if (!config->line[i].has_newline)
			continue;
		if (config->line[i].crlf)
			crlf++;
		else
			lf++;
	}
	return crlf > lf ? 2 : (lf > 0 ? 1 : 0);
}

static void begin(struct writer *writer, char *out, size_t capacity)
{
	writer->out = out;
	writer->capacity = capacity - 1;	/* keep room for the NUL */
	writer->used = 0;
	writer->failed = 0;
}

int tai_config_apply(const struct tai_config *config, const struct tai_plan *plan,
	const char *plugin_path, char *out, size_t capacity, size_t *out_length)
{
	struct writer writer;
	const char *nl = "\n";
	int i;

	if (!config || !plan || !plugin_path || !out || capacity < 1 || !out_length)
		return -1;
	if (newline_style(config) == 2)
		nl = "\r\n";
	begin(&writer, out, capacity);

	for (i = 0; i < config->line_count; i++) {
		const struct tai_line *line = &config->line[i];

		if (change_at(plan, i))
			put_text(&writer, "# ");
		put(&writer, config->text + line->offset, line->length);
		if (line->has_newline)
			put(&writer, line->crlf ? "\r\n" : "\n", line->crlf ? 2 : 1);
		if (i == plan->insert_after) {
			if (!line->has_newline)
				put_text(&writer, nl);
			put_text(&writer, plugin_path);
			put_text(&writer, nl);
		}
	}
	if (plan->insert_after < 0 && !plan->already_installed) {
		if (config->line_count > 0 && !config->line[config->line_count - 1].has_newline)
			put_text(&writer, nl);
		if (plan->needs_kernel_section) {
			put_text(&writer, "*KERNEL");
			put_text(&writer, nl);
		}
		put_text(&writer, plugin_path);
		put_text(&writer, nl);
	}
	if (writer.failed)
		return -2;
	out[writer.used] = '\0';
	*out_length = writer.used;
	return 0;
}

int tai_config_diff(const struct tai_config *config, const struct tai_plan *plan,
	const char *plugin_path, char *out, size_t capacity, size_t *out_length)
{
	struct writer writer;
	int i;

	if (!config || !plan || !plugin_path || !out || capacity < 1 || !out_length)
		return -1;
	begin(&writer, out, capacity);
	if (plan->already_installed && plan->count == 0) {
		put_text(&writer, "no change: already installed\n");
	} else {
		for (i = 0; i < plan->count; i++) {
			const struct tai_change *change = &plan->change[i];
			const char *line = config->text + change->offset;

			put_text(&writer, "- ");
			put(&writer, line, change->length);
			put_text(&writer, "\n+ # ");
			put(&writer, line, change->length);
			put_text(&writer, "\n");
		}
		if (!plan->already_installed) {
			if (plan->needs_kernel_section)
				put_text(&writer, "+ *KERNEL\n");
			put_text(&writer, "+ ");
			put_text(&writer, plugin_path);
			put_text(&writer, "\n");
		}
	}
	if (writer.failed)
		return -2;
	out[writer.used] = '\0';
	*out_length = writer.used;
	return 0;
}

int tai_config_verify(const struct tai_config *before, const char *after_text,
	size_t after_length, const char *plugin_path)
{
	struct tai_config_info info;
	struct tai_config *after;
	int i, j, have_entry = 0;

	if (!before || !after_text || !plugin_path)
		return -1;
	after = malloc(sizeof(*after));
	if (!after)
		return -1;
	if (tai_config_load(after_text, after_length, after) < 0) {
		free(after);
		return -5;
	}
	tai_config_inspect(after, &info);
	if (!info.vitalink_under_kernel) {
		free(after);
		return -2;
	}
	if (info.conflicts_active) {
		free(after);
		return -3;
	}
	for (i = 0; i < after->line_count; i++) {
		const struct tai_line *line = &after->line[i];
		if (line->kind != TAI_LINE_ENTRY || line->plugin != TAI_PLUGIN_VITALINK)
			continue;
		if (line->length == strlen(plugin_path) &&
		    !memcmp(after_text + line->offset, plugin_path, line->length))
			have_entry = 1;
	}
	if (!have_entry) {
		free(after);
		return -6;
	}
	/* Every line the user had, apart from blank lines, must still be there and
	 * in the same order. Conflicts may (must, given the -3 check) come back
	 * commented out ("# " + the original line, as tai_config_apply writes it),
	 * but they must not disappear. */
	j = 0;
	for (i = 0; i < before->line_count; i++) {
		const struct tai_line *want = &before->line[i];
		int found = 0, conflict;

		if (want->kind == TAI_LINE_BLANK)
			continue;
		conflict = want->kind == TAI_LINE_ENTRY && is_conflict(want->plugin);
		for (; j < after->line_count; j++) {
			const struct tai_line *have = &after->line[j];
			const char *h = after_text + have->offset;
			size_t hl = have->length;

			if (conflict && have->kind == TAI_LINE_COMMENT) {
				while (hl > 0 && (*h == '#' || *h == ';' || *h == ' ' || *h == '\t')) {
					h++;
					hl--;
				}
			}
			if (hl == want->length &&
			    !memcmp(h, before->text + want->offset, want->length)) {
				found = 1;
				j++;
				break;
			}
		}
		if (!found) {
			free(after);
			return -4;
		}
	}
	free(after);
	return 0;
}

uint64_t tai_config_checksum(const char *text, size_t length)
{
	uint64_t hash = 0xcbf29ce484222325ULL;
	size_t i;

	if (!text)
		return 0;
	for (i = 0; i < length; i++) {
		hash ^= (unsigned char)text[i];
		hash *= 0x100000001b3ULL;
	}
	return hash;
}

const char *tai_plugin_name(int plugin)
{
	if (plugin < 0 || plugin >= TAI_PLUGIN_COUNT)
		return "unknown";
	return plugin_display[plugin];
}
