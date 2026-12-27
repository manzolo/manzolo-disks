/* test-settings.c - the language: English, unless one was chosen or told. */
#include <glib/gstdio.h>

#include "i18n.h"
#include "settings.h"

int
main (int argc, char **argv)
{
  gchar *dir = g_dir_make_tmp ("manzolo-disks-XXXXXX", NULL);
  gchar *folder = g_build_filename (dir, "manzolo-disks", NULL);
  gchar *file = g_build_filename (folder, "settings.ini", NULL);
  gchar *text = NULL;

  /* before GLib looks at it: it does so once */
  g_setenv ("XDG_CONFIG_HOME", dir, TRUE);
  g_setenv ("LANG", "it_IT.UTF-8", TRUE);
  g_setenv ("LANGUAGE", "it", TRUE);
  g_unsetenv ("MANZOLO_DISKS_LANGUAGE");

  g_assert_cmpstr (md_settings_language (), ==, "en");      /* not that of the system */
  g_setenv ("MANZOLO_DISKS_LANGUAGE", "it_IT.UTF-8", TRUE);
  g_assert_cmpstr (md_settings_language (), ==, "it");
  g_setenv ("MANZOLO_DISKS_LANGUAGE", "xx", TRUE);
  g_assert_cmpstr (md_settings_language (), ==, "en");

  /* the one chosen in the window is before the one told */
  g_setenv ("MANZOLO_DISKS_LANGUAGE", "it", TRUE);
  g_assert_true (md_settings_keep_language ("en"));
  g_assert_cmpstr (md_settings_language (), ==, "en");
  g_unsetenv ("MANZOLO_DISKS_LANGUAGE");
  g_assert_true (md_settings_keep_language ("it"));
  g_assert_cmpstr (md_settings_language (), ==, "it");

  /* what else is in the file stays; a language that is not there is not taken */
  g_assert_true (g_file_set_contents (file, "[other]\nkey=7\n[view]\nlanguage=xx\n", -1, NULL));
  g_assert_cmpstr (md_settings_language (), ==, "en");
  g_assert_true (md_settings_keep_language ("it"));
  g_assert_true (g_file_get_contents (file, &text, NULL, NULL));
  g_assert_nonnull (g_strstr_len (text, -1, "key=7"));
  g_free (text);

  /* a file that is not one of settings is left as it is */
  g_assert_true (g_file_set_contents (file, "something else\n", -1, NULL));
  g_assert_false (md_settings_keep_language ("it"));
  g_assert_true (g_file_get_contents (file, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, "something else\n");
  g_free (text);

  g_unlink (file);
  g_rmdir (folder);
  /* a place where nothing can be written: it says so */
  g_assert_true (g_file_set_contents (folder, "", -1, NULL));
  g_assert_false (md_settings_keep_language ("it"));
  g_unlink (folder);
  g_rmdir (dir);
  g_free (file);
  g_free (folder);
  g_free (dir);
  return 0;
}
