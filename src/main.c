/* main.c - Manzolo Disks: the disks drawn as they are, to copy one on
 * another and to make images of them. */
#include <gtk/gtk.h>

#include "i18n.h"
#include "window.h"

static void
activate (GtkApplication *app, gpointer data)
{
  GList *windows = gtk_application_get_windows (app);

  gtk_window_present (GTK_WINDOW (windows != NULL ? windows->data
                                                  : md_window_new (app)));
}

int
main (int argc, char **argv)
{
  const gchar        *asked = g_getenv ("MANZOLO_DISKS_LANGUAGE");
  const gchar * const *names = g_get_language_names ();
  GtkApplication     *app;
  gint                status;

  if (argc == 2 && g_strcmp0 (argv[1], "--version") == 0)
    {
      g_print ("manzolo-disks %s\n", APP_VERSION);
      return 0;
    }
  /* The language of the system, where there is a translation for it. */
  if (asked == NULL && names != NULL && names[0] != NULL)
    asked = names[0];
  if (asked != NULL && g_str_has_prefix (asked, "it"))
    md_language_set ("it");

  /* Not one for the whole session: started as root, from a rescue system,
   * there is no session to ask. */
  app = gtk_application_new (APP_ID, G_APPLICATION_NON_UNIQUE);
  g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
  status = g_application_run (G_APPLICATION (app), argc, argv);
  g_object_unref (app);
  return status;
}
