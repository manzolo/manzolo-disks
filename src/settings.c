/* settings.c - what the program remembers. See settings.h. */
#include "settings.h"

#include "i18n.h"

static gchar *
settings_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "manzolo-disks", "settings.ini", NULL);
}

const gchar *
md_settings_language (void)
{
  const gchar *told = g_getenv ("MANZOLO_DISKS_LANGUAGE");
  GKeyFile    *file = g_key_file_new ();
  gchar       *path = settings_path (), *kept = NULL;
  const gchar *language = "en";

  if (g_key_file_load_from_file (file, path, G_KEY_FILE_NONE, NULL))
    kept = g_key_file_get_string (file, "view", "language", NULL);
  if (kept != NULL && md_language_exists (kept))
    language = g_intern_string (kept);
  else if (told != NULL)
    {
      /* "it_IT.UTF-8" is "it" */
      gchar *two = g_strndup (told, 2);

      if (md_language_exists (two))
        language = g_intern_string (two);
      g_free (two);
    }
  g_free (kept);
  g_free (path);
  g_key_file_unref (file);
  return language;
}

gboolean
md_settings_keep_language (const gchar *language)
{
  GKeyFile *file = g_key_file_new ();
  gchar    *path = settings_path (), *dir = g_path_get_dirname (path);
  GError   *error = NULL;
  gboolean  kept = FALSE;

  /* A file that is there and cannot be read is not written over: what is in
   * it would be lost. */
  if (g_key_file_load_from_file (file, path, G_KEY_FILE_KEEP_COMMENTS, &error) ||
      g_error_matches (error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
    {
      g_key_file_set_string (file, "view", "language", language);
      kept = g_mkdir_with_parents (dir, 0700) == 0 &&
             g_key_file_save_to_file (file, path, NULL);
    }
  g_clear_error (&error);
  g_free (dir);
  g_free (path);
  g_key_file_unref (file);
  return kept;
}
