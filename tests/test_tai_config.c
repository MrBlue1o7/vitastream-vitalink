/* Host tests for the Vita Link installer's config.txt checker and editor.
 * No VitaSDK needed: the module does no I/O, so the whole install decision and
 * its safety invariants are testable here. */
#include <stdio.h>
#include <string.h>

#include "tai_config.h"

#define PLUGIN	"ur0:tai/vitastream_vitalink.skprx"
#define OTHER	"ux0:tai/vitastream_vitalink.skprx"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("FAIL line %d: %s\n", __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static struct tai_config config;
static struct tai_plan plan;
static char output[8192];
static char diff[4096];

static int load(const char *text)
{
	return tai_config_load(text, strlen(text), &config);
}

/* Runs plan -> apply -> verify on the current config and returns the output. */
static const char *install(const char *text, const char *plugin)
{
	size_t length = 0;

	if (load(text) != 0) {
		CHECK(0);
		return "";
	}
	if (tai_config_plan(&config, plugin, &plan) != 0) {
		CHECK(0);
		return "";
	}
	if (tai_config_apply(&config, &plan, plugin, output, sizeof(output), &length) != 0) {
		CHECK(0);
		return "";
	}
	if (tai_config_verify(&config, output, length, plugin) != 0) {
		printf("verify failed for input:\n%s\noutput:\n%s\n", text, output);
		CHECK(0);
	}
	return output;
}

static void test_empty_file(void)
{
	const char *result = install("", PLUGIN);

	CHECK(config.line_count == 0);
	CHECK(plan.count == 0);
	CHECK(!plan.already_installed);
	CHECK(plan.needs_kernel_section);
	CHECK(plan.insert_after == -1);
	CHECK(strcmp(result, "*KERNEL\n" PLUGIN "\n") == 0);
}

static void test_stock_vitastream_is_replaced(void)
{
	const char *text = "*KERNEL\nur0:tai/vitastream.skprx\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.count == 1);
	CHECK(!plan.already_installed);
	CHECK(!plan.needs_kernel_section);
	CHECK(plan.insert_after == 1);
	CHECK(strcmp(result, "*KERNEL\n# ur0:tai/vitastream.skprx\n" PLUGIN "\n") == 0);
}

static void test_second_run_changes_nothing(void)
{
	const char *first = "*KERNEL\nur0:tai/vitastream.skprx\n";
	const char *installed = install(first, PLUGIN);
	char installed_copy[256];
	size_t length = 0;

	CHECK(strlen(installed) < sizeof(installed_copy));
	strcpy(installed_copy, installed);

	if (load(installed_copy) != 0) {
		CHECK(0);
		return;
	}
	CHECK(tai_config_plan(&config, PLUGIN, &plan) == 0);
	CHECK(plan.already_installed);
	CHECK(plan.count == 0);
	CHECK(tai_config_apply(&config, &plan, PLUGIN, output, sizeof(output), &length) == 0);
	CHECK(strcmp(output, installed_copy) == 0);	/* byte for byte */
	CHECK(tai_config_verify(&config, output, length, PLUGIN) == 0);
}

static void test_messy_config_keeps_everything_else(void)
{
	const char *text =
		"# my config\n"
		"*KERNEL\n"
		"ur0:tai/other.skprx\n"
		"ur0:tai/udcd_uvc.skprx\n"
		"\n"
		"*MAIN\n"
		"ur0:tai/henkaku.skprx\n"
		"#ur0:tai/vitastream.skprx\n"
		"ur0:tai/vitastream.skprx # old build\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.count == 2);			/* udcd_uvc and the trailing stock line */
	CHECK(plan.insert_after == 3);		/* last real line of *KERNEL, not the blank one */
	CHECK(strstr(result, "*KERNEL\nur0:tai/other.skprx\n# ur0:tai/udcd_uvc.skprx\n"
			     PLUGIN "\n") != NULL);
	CHECK(strstr(result, "*MAIN\nur0:tai/henkaku.skprx\n") != NULL);
	CHECK(strstr(result, "#ur0:tai/vitastream.skprx\n") != NULL);	/* not double-commented */
	CHECK(strstr(result, "# ur0:tai/vitastream.skprx # old build\n") != NULL);
}

static void test_already_installed_but_conflicting(void)
{
	const char *text = "*KERNEL\n" PLUGIN "\nur0:tai/vitastream.skprx\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.already_installed);
	CHECK(plan.count == 1);			/* the conflict is still cleaned up */
	CHECK(plan.insert_after == -1);		/* but no second entry is added */
	CHECK(strcmp(result, "*KERNEL\n" PLUGIN "\n# ur0:tai/vitastream.skprx\n") == 0);
}

static void test_crlf_is_preserved(void)
{
	const char *text = "*KERNEL\r\nur0:tai/udcd_uvc.skprx\r\n";
	const char *result = install(text, PLUGIN);

	CHECK(strcmp(result, "*KERNEL\r\n# ur0:tai/udcd_uvc.skprx\r\n" PLUGIN "\r\n") == 0);
}

static void test_missing_final_newline(void)
{
	const char *text = "*KERNEL\nur0:tai/vitastream.skprx";
	const char *result = install(text, PLUGIN);

	CHECK(strcmp(result, "*KERNEL\n# ur0:tai/vitastream.skprx\n" PLUGIN "\n") == 0);
}

static void test_missing_final_newline_without_conflict(void)
{
	const char *text = "*KERNEL\nur0:tai/other.skprx";
	const char *result = install(text, PLUGIN);

	CHECK(strcmp(result, "*KERNEL\nur0:tai/other.skprx\n" PLUGIN "\n") == 0);
}

static void test_entry_outside_kernel_is_reported(void)
{
	const char *text = "*MAIN\nur0:tai/vitastream.skprx\n*KERNEL\nur0:tai/henkaku.skprx\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.count == 1);			/* the misplaced entry is commented too */
	CHECK(plan.insert_after == 3);
	CHECK(strstr(result, "*MAIN\n# ur0:tai/vitastream.skprx\n*KERNEL\nur0:tai/henkaku.skprx\n"
			     PLUGIN "\n") != NULL);
}

static void test_inspect_counts(void)
{
	const char *text =
		"*KERNEL\n"
		"ur0:tai/vitastream.skprx\n"
		"# ur0:tai/udcd_uvc.skprx\n"
		"ux0:tai/vitastream_vitalink.skprx\n"
		"*MAIN\n"
		"ur0:tai/vitastream_vitalink.skprx\n";
	struct tai_config_info info;

	CHECK(load(text) == 0);
	tai_config_inspect(&config, &info);
	CHECK(info.kernel_section);
	CHECK(info.conflicts_active == 1);
	CHECK(info.conflicts_disabled == 1);
	CHECK(info.vitalink_active == 2);
	CHECK(info.vitalink_under_kernel);
	CHECK(strcmp(tai_plugin_name(TAI_PLUGIN_UDCD_UVC), "udcd_uvc") == 0);
	CHECK(strcmp(tai_plugin_name(-5), "unknown") == 0);
}

static void test_case_and_path_variants(void)
{
	const char *text = "*KERNEL\nux0:tai/VitaStream.SKPRX\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.count == 1);
	CHECK(strstr(result, "# ux0:tai/VitaStream.SKPRX\n" PLUGIN "\n") != NULL);
}

static void test_unknown_plugins_are_left_alone(void)
{
	const char *text = "*KERNEL\nur0:tai/notvitastream.skprx\nur0:tai/psvshell.skprx\n";
	const char *result = install(text, PLUGIN);

	CHECK(plan.count == 0);
	CHECK(strstr(result, "ur0:tai/notvitastream.skprx\nur0:tai/psvshell.skprx\n" PLUGIN "\n") != NULL);
}

static void test_diff_output(void)
{
	const char *text = "*KERNEL\nur0:tai/vitastream.skprx\n";
	size_t length = 0;

	CHECK(load(text) == 0);
	CHECK(tai_config_plan(&config, PLUGIN, &plan) == 0);
	CHECK(tai_config_diff(&config, &plan, PLUGIN, diff, sizeof(diff), &length) == 0);
	CHECK(strstr(diff, "- ur0:tai/vitastream.skprx\n") != NULL);
	CHECK(strstr(diff, "+ # ur0:tai/vitastream.skprx\n") != NULL);
	CHECK(strstr(diff, "+ " PLUGIN "\n") != NULL);

	CHECK(load("*KERNEL\n" PLUGIN "\n") == 0);
	CHECK(tai_config_plan(&config, PLUGIN, &plan) == 0);
	CHECK(tai_config_diff(&config, &plan, PLUGIN, diff, sizeof(diff), &length) == 0);
	CHECK(strstr(diff, "no change") != NULL);
}

static void test_verify_catches_unsafe_results(void)
{
	const char *text = "*KERNEL\nur0:tai/vitastream.skprx\n";
	const char *lost = "*KERNEL\n" PLUGIN "\n";	/* the user's other line is gone */
	const char *conflicting = "*KERNEL\nur0:tai/vitastream.skprx\n" PLUGIN "\n";
	const char *not_ours = "*KERNEL\n" OTHER "\n";

	CHECK(load(text) == 0);
	CHECK(tai_config_verify(&config, lost, strlen(lost), PLUGIN) == -4);
	CHECK(tai_config_verify(&config, conflicting, strlen(conflicting), PLUGIN) == -3);
	CHECK(tai_config_verify(&config, not_ours, strlen(not_ours), PLUGIN) == -6);
	CHECK(tai_config_verify(&config, "*KERNEL\n", 8, PLUGIN) == -2);	/* 8 = strlen; 9 included the NUL (-5) */
	CHECK(tai_config_verify(&config, "a\0b", 3, PLUGIN) == -5);
	CHECK(tai_config_verify(&config, NULL, 0, PLUGIN) == -1);
}

static void test_rejects_bad_input(void)
{
	static char huge[TAI_CONFIG_MAX_SIZE + 2];
	static char many[4096];
	const char nul[] = "a\0b";
	size_t used = 0;
	int i;

	CHECK(tai_config_load(NULL, 0, &config) == -1);
	CHECK(tai_config_load("", 0, NULL) == -1);
	CHECK(tai_config_load(nul, sizeof(nul), &config) == -3);
	memset(huge, 'x', sizeof(huge));
	CHECK(tai_config_load(huge, sizeof(huge), &config) == -2);
	for (i = 0; i < 1100; i++) {
		many[used++] = 'x';
		many[used++] = '\n';
	}
	CHECK(tai_config_load(many, used, &config) == -4);

	CHECK(load("*KERNEL\n") == 0);
	CHECK(tai_config_plan(&config, NULL, &plan) == -1);
	CHECK(tai_config_plan(&config, "", &plan) == -1);
	CHECK(tai_config_apply(&config, &plan, PLUGIN, output, 4, &used) == -2);
	CHECK(tai_config_apply(NULL, &plan, PLUGIN, output, sizeof(output), &used) == -1);
}

static void test_checksum(void)
{
	const char *a = "*KERNEL\nur0:tai/vitastream_vitalink.skprx\n";
	const char *b = "*KERNEL\nur0:tai/vitastream_vitalink.skprx";

	CHECK(tai_config_checksum(a, strlen(a)) == tai_config_checksum(a, strlen(a)));
	CHECK(tai_config_checksum(a, strlen(a)) != tai_config_checksum(b, strlen(b)));
	CHECK(tai_config_checksum(a, strlen(a) - 1) != tai_config_checksum(a, strlen(a)));
	CHECK(tai_config_checksum(NULL, 0) == 0);
}

int main(void)
{
	test_empty_file();
	test_stock_vitastream_is_replaced();
	test_second_run_changes_nothing();
	test_messy_config_keeps_everything_else();
	test_already_installed_but_conflicting();
	test_crlf_is_preserved();
	test_missing_final_newline();
	test_missing_final_newline_without_conflict();
	test_entry_outside_kernel_is_reported();
	test_inspect_counts();
	test_case_and_path_variants();
	test_unknown_plugins_are_left_alone();
	test_diff_output();
	test_verify_catches_unsafe_results();
	test_rejects_bad_input();
	test_checksum();

	if (failures) {
		printf("tai_config: %d failure(s)\n", failures);
		return 1;
	}
	puts("tai_config: parsing, planning, idempotency, CRLF, byte-preserving edit, "
	     "diff, verify and checksum passed");
	return 0;
}
