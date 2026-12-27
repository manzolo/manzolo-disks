/* main.c - Manzolo Disks: the disks drawn as they are, to copy one on
 * another and to make images of them. */
#include <gtk/gtk.h>

#include "i18n.h"
#include "settings.h"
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
  GtkApplication *app;
  gint            status;

  if (argc == 2 && g_strcmp0 (argv[1], "--version") == 0)
    {
      g_print ("manzolo-disks %s\n", APP_VERSION);
      return 0;
    }
  md_language_set (md_settings_language ());

  /* Not one for the whole session: started as root, from a rescue system,
   * there is no session to ask. */
  app = gtk_application_new (APP_ID, G_APPLICATION_NON_UNIQUE);
  g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
  status = g_application_run (G_APPLICATION (app), argc, argv);
  g_object_unref (app);
  return status;
}
