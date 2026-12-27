/* gui-drive.c - the real window, told what to do from the command line: for
 * a run with the real tool on disks that may be written, in a machine made
 * for it (see the README). Nothing here knows of a disk: it does what a
 * person would with the mouse, answers YES to the question of the tool, and
 * prints what the boxes say, for who called it to judge.
 *
 *   gui-drive OUTPUT_DIR COMMAND...
 *
 *   select:DISK                 a click on a disk
 *   select:DISK:PIECE           a click on a piece of it: a partition by its
 *                               name, or "free" (its first free space),
 *                               "free2"...
 *   copy                        Copy
 *   paste:part | paste:bytes    Paste a disk, partition by partition or every
 *                               byte
 *   paste:same | paste:max [:keep]   Paste a partition, of the same size or
 *                               as large as the free space, with the
 *                               identifiers of the original if "keep"
 *   new:FS[:LABEL[:MEGABYTES]]  a new partition in the free space that is
 *                               chosen (FS as the tool calls it: ext4, ntfs,
 *                               vfat, exfat, btrfs, xfs, swap, none)
 *   edit:LABEL:NAME             the label and the GPT name of the partition
 *                               that is chosen ("=" leaves one as it is)
 *   delete                      the partition that is chosen, deleted
 *   mount | unmount | eject     as the menu does
 *   image:DIR:NAME:FORMAT:smart|full     Disk to image
 *   part-image:DIR:NAME:FORMAT           the partition chosen to an image
 *   write:FILE                  Image to disk (the disk that is chosen)
 *   convert:FILE:DIR:NAME:FORMAT         Image to image
 *   shot:NAME                   a picture of the window in OUTPUT_DIR/NAME.png
 *   refuse                      the next question is answered no
 *   stop:SECONDS                the next work is stopped with its button,
 *                               after that long
 *
 * It prints "DISABLED <action>" (greyed in the menu), "WAS <label> | <name>"
 * (what the box of a change showed), "QUESTION <text>", "MESSAGE <title> | <text>", "NO-SUCH-PIECE",
 * "FIT <text>" / "FIT-REFUSED <text>" (what the box of the paste says of a smaller disk),
 * "PASTE-REFUSED"
 * (the box of the paste has nothing to continue with) on one line each.
 */
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#include "engine.h"
#include "window.h"

static GtkApplication *app;
static GtkWidget      *window;
static const gchar    *out_dir;
static gchar         **commands;
static guint           at, ticks, seen_for, picture;
static const gchar    *seen_name;
static gboolean        started, refuse, image_set;
static guint           image_for;
static gint            stop_after = -1;   /* in ticks; -1: not asked */
static gchar         **pending;     /* the command whose box is awaited */

static GtkWidget *
toplevel_named (const gchar *name)
{
  GList     *all = gtk_window_list_toplevels (), *l;
  GtkWidget *found = NULL;

  for (l = all; l != NULL && found == NULL; l = l->next)
    if (gtk_widget_get_visible (l->data) &&
        strcmp (gtk_widget_get_name (l->data), name) == 0)
      found = l->data;
  g_list_free (all);
  return found;
}

static GtkWidget *
seen (const gchar *name)
{
  GtkWidget *found = toplevel_named (name);

  /* asked for more than one name at every tick: each keeps its own count */
  if (found == NULL)
    {
      if (seen_name == name)
        seen_name = NULL;
      return NULL;
    }
  if (seen_name != name)
    {
      seen_name = name;
      seen_for = 0;
      return NULL;
    }
  return ++seen_for >= 4 ? found : NULL;
}

static void
find_type (GtkWidget *widget, gpointer data)
{
  gpointer *search = data;

  if (search[1] != NULL)
    return;
  if (G_TYPE_CHECK_INSTANCE_TYPE (widget, (GType) search[0]))
    {
      search[1] = widget;
      return;
    }
  if (GTK_IS_CONTAINER (widget))
    gtk_container_forall (GTK_CONTAINER (widget), find_type, data);
}

static GtkWidget *
inside (GtkWidget *widget, GType type)
{
  gpointer search[2] = { (gpointer) type, NULL };

  find_type (widget, search);
  return search[1];
}

static void
find_name (GtkWidget *widget, gpointer data)
{
  gpointer *search = data;   

  if (search[1] != NULL)
    return;
  if (strcmp (gtk_widget_get_name (widget), search[0]) == 0)
    {
      search[1] = widget;
      return;
    }
  if (GTK_IS_CONTAINER (widget))
    gtk_container_forall (GTK_CONTAINER (widget), find_name, data);
}

static GtkWidget *
named (GtkWidget *widget, const gchar *name)
{
  gpointer search[2] = { (gpointer) name, NULL };

  find_name (widget, search);
  return search[1];
}

static void
shot (GtkWidget *widget, const gchar *name)
{
  gint             w, h;
  cairo_surface_t *surface;
  cairo_t         *cr;
  gchar           *file = g_strdup_printf ("%s.png", name);
  gchar           *path = g_build_filename (out_dir, file, NULL);

  /* what changed a moment ago is laid out first: a widget that waits for
   * its place cannot be drawn */
  while (gtk_events_pending ())
    gtk_main_iteration ();
  /* the events may all be served and the place still not given: it is given
   * at the next frame, which may not have come */
  gtk_container_check_resize (GTK_CONTAINER (gtk_widget_get_toplevel (widget)));
  w = gtk_widget_get_allocated_width (widget);
  h = gtk_widget_get_allocated_height (widget);
  surface = cairo_image_surface_create (CAIRO_FORMAT_RGB24, w, h);
  cr = cairo_create (surface);
  gtk_widget_draw (widget, cr);
  cairo_surface_write_to_png (surface, path);
  cairo_destroy (cr);
  cairo_surface_destroy (surface);
  g_free (path);
  g_free (file);
}

static void
say (const gchar *what, GtkWidget *dialog)
{
  gchar *title = NULL, *text = NULL, *flat;

  g_object_get (dialog, "text", &title, "secondary-text", &text, NULL);
  flat = g_strdup (text != NULL ? text : "");
  g_strdelimit (flat, "\n", ' ');
  g_print ("%s %s | %s\n", what, title != NULL ? title : "", flat);
  g_free (flat);
  g_free (title);
  g_free (text);
}

static gboolean
activate_now (gpointer name)
{
  g_action_group_activate_action (G_ACTION_GROUP (window), name, NULL);
  return G_SOURCE_REMOVE;
}

/* An action of the menu, if it can be chosen now: a greyed one is told. */
static gboolean
act (const gchar *name)
{
  if (!g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), name)))
    {
      g_print ("DISABLED %s\n", name);
      return FALSE;
    }
  g_idle_add (activate_now, (gpointer) g_intern_string (name));
  return TRUE;
}

static gboolean
start_now (gpointer job)
{
  md_window_start (window, job);
  return G_SOURCE_REMOVE;
}

static gboolean
idle (void)
{
  return !md_window_is_busy (window) && toplevel_named ("md-message") == NULL &&
         toplevel_named ("md-question") == NULL && toplevel_named ("md-paste") == NULL &&
         toplevel_named ("md-paste-partition") == NULL &&
         toplevel_named ("md-new-partition") == NULL &&
         toplevel_named ("md-edit-partition") == NULL &&
         toplevel_named ("md-image") == NULL;
}

static gint
format_index (const gchar *format)
{
  static const gchar *formats[] = { "qcow2", "vpc", "vmdk", "vdi", "raw" };
  guint i;

  for (i = 0; i < G_N_ELEMENTS (formats); i++)
    if (strcmp (formats[i], format) == 0)
      return (gint) i;
  g_error ("no such format: %s", format);
  return 0;
}

/* The boxes that come by themselves: answered whenever they are there. */
static void
answer_boxes (void)
{
  GtkWidget *box;
  gchar     *name;

  /* how far the bar says the work is: each tenth, once */
  if ((box = toplevel_named ("md-progress")) != NULL)
    {
      static gint last = -1;
      gint tenth = (gint) (10 * gtk_progress_bar_get_fraction (
          GTK_PROGRESS_BAR (inside (box, GTK_TYPE_PROGRESS_BAR))));

      if (tenth != last)
        g_print ("BAR %d%%\n", 10 * (last = tenth));
    }
  if (stop_after >= 0 && (box = toplevel_named ("md-progress")) != NULL &&
      stop_after-- == 0)
    {
      GtkWidget *bar = inside (box, GTK_TYPE_PROGRESS_BAR);

      name = g_strdup_printf ("%02u-progress", ++picture);
      shot (box, name);
      g_free (name);
      g_print ("STOP at %.2f\n", gtk_progress_bar_get_fraction (GTK_PROGRESS_BAR (bar)));
      gtk_button_clicked (GTK_BUTTON (inside (inside (box, GTK_TYPE_BUTTON_BOX),
                                              GTK_TYPE_BUTTON)));
    }

  if ((box = seen ("md-question")) != NULL)
    {
      say ("QUESTION", box);
      name = g_strdup_printf ("%02u-question", ++picture);
      shot (box, name);
      g_free (name);
      gtk_dialog_response (GTK_DIALOG (box), refuse ? GTK_RESPONSE_CANCEL : GTK_RESPONSE_YES);
      refuse = FALSE;
    }
  else if ((box = seen ("md-message")) != NULL)
    {
      say ("MESSAGE", box);
      name = g_strdup_printf ("%02u-message", ++picture);
      shot (box, name);
      g_free (name);
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CLOSE);
      /* what was answered with a box has no other box to wait for */
      if (pending != NULL && strcmp (pending[0], "image") != 0)
        g_clear_pointer (&pending, g_strfreev);
    }
  else if (pending != NULL && strcmp (pending[0], "new") == 0 &&
           (box = seen ("md-new-partition")) != NULL)
    {
      static const gchar *known[] = { "ext4", "ntfs", "vfat", "exfat", "btrfs", "xfs", "swap", "none" };
      guint i;

      for (i = 0; i < G_N_ELEMENTS (known); i++)
        if (strcmp (known[i], pending[1]) == 0)
          gtk_combo_box_set_active (GTK_COMBO_BOX (inside (box, GTK_TYPE_COMBO_BOX_TEXT)), (gint) i);
      if (pending[2] != NULL)
        {
          gtk_entry_set_text (GTK_ENTRY (named (box, "md-label")), pending[2]);
          if (pending[3] != NULL)
            gtk_spin_button_set_value (GTK_SPIN_BUTTON (named (box, "md-size")), atof (pending[3]));
        }
      while (gtk_events_pending ())
        gtk_main_iteration ();
      name = g_strdup_printf ("%02u-new", ++picture);
      shot (box, name);
      g_free (name);
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      g_clear_pointer (&pending, g_strfreev);
    }
  else if (pending != NULL && strcmp (pending[0], "edit") == 0 &&
           (box = seen ("md-edit-partition")) != NULL)
    {
      g_print ("WAS %s | %s\n", gtk_entry_get_text (GTK_ENTRY (named (box, "md-label"))),
               gtk_entry_get_text (GTK_ENTRY (named (box, "md-name"))));
      if (strcmp (pending[1], "=") != 0)
        gtk_entry_set_text (GTK_ENTRY (named (box, "md-label")), pending[1]);
      if (pending[2] != NULL && strcmp (pending[2], "=") != 0)
        gtk_entry_set_text (GTK_ENTRY (named (box, "md-name")), pending[2]);
      name = g_strdup_printf ("%02u-edit", ++picture);
      shot (box, name);
      g_free (name);
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      g_clear_pointer (&pending, g_strfreev);
    }
  else if (pending != NULL && strcmp (pending[0], "paste") == 0 &&
           (box = seen ("md-paste-partition")) != NULL)
    {
      GtkWidget *go = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      GtkWidget *grow = named (box, "md-grow"), *keep = named (box, "md-keep");
      gboolean   max = g_strcmp0 (pending[1], "max") == 0;
      gboolean   same = pending[1] != NULL && pending[2] != NULL &&
                        strcmp (pending[2], "keep") == 0;

      if (!gtk_widget_get_sensitive (go) || (max && !gtk_widget_get_sensitive (grow)) ||
          (same && !gtk_widget_get_sensitive (keep)))
        {
          g_print ("PASTE-REFUSED\n");
          name = g_strdup_printf ("%02u-paste", ++picture);
          shot (box, name);
          g_free (name);
          gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CANCEL);
        }
      else
        {
          gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (grow), max);
          gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (keep), same);
          while (gtk_events_pending ())
            gtk_main_iteration ();
          name = g_strdup_printf ("%02u-paste", ++picture);
          shot (box, name);
          g_free (name);
          gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
        }
      g_clear_pointer (&pending, g_strfreev);
    }
  else if (pending != NULL && strcmp (pending[0], "paste") == 0 &&
           (box = seen ("md-paste")) != NULL)
    {
      GtkWidget *first = inside (box, GTK_TYPE_RADIO_BUTTON);
      GtkWidget *go = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      GSList    *group = gtk_radio_button_get_group (GTK_RADIO_BUTTON (first)), *l;
      GtkWidget *wanted = first;

      if (g_strcmp0 (pending[1], "bytes") == 0)
        for (l = group; l != NULL; l = l->next)
          if (l->data != (gpointer) first)
            wanted = l->data;
      name = g_strdup_printf ("%02u-paste", ++picture);
      shot (box, name);
      g_free (name);
      /* what the box says of a disk that is smaller */
      if (named (box, "md-fit-note") != NULL)
        g_print ("FIT %s\n", gtk_label_get_text (GTK_LABEL (named (box, "md-fit-note"))));
      if (named (box, "md-fit-refused") != NULL)
        g_print ("FIT-REFUSED %s\n", gtk_label_get_text (GTK_LABEL (named (box, "md-fit-refused"))));
      if (!gtk_widget_get_sensitive (go) || !gtk_widget_get_sensitive (wanted))
        {
          g_print ("PASTE-REFUSED\n");
          gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CANCEL);
        }
      else
        {
          gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (wanted), TRUE);
          gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
        }
      g_clear_pointer (&pending, g_strfreev);
    }
  else if (pending != NULL && strcmp (pending[0], "image") == 0 &&
           (box = toplevel_named ("md-image")) != NULL)
    {
      /* set once, then left a moment: the folder is chosen in its own time */
      if (!image_set)
        {
          gtk_combo_box_set_active (GTK_COMBO_BOX (inside (box, GTK_TYPE_COMBO_BOX_TEXT)),
                                    format_index (pending[3]));
          gtk_entry_set_text (GTK_ENTRY (inside (box, GTK_TYPE_ENTRY)), pending[2]);
          gtk_file_chooser_set_filename (
              GTK_FILE_CHOOSER (inside (box, GTK_TYPE_FILE_CHOOSER_BUTTON)), pending[1]);
          if (pending[4] != NULL && strcmp (pending[4], "full") == 0)
            {
              GtkWidget *first = inside (box, GTK_TYPE_RADIO_BUTTON);
              GSList    *l;

              for (l = gtk_radio_button_get_group (GTK_RADIO_BUTTON (first)); l != NULL; l = l->next)
                if (l->data != (gpointer) first)
                  gtk_toggle_button_set_active (l->data, TRUE);
            }
          image_set = TRUE;
          image_for = 0;
        }
      else if (++image_for >= 10)
        {
          image_set = FALSE;
          name = g_strdup_printf ("%02u-image", ++picture);
          shot (box, name);
          g_free (name);
          gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
          g_clear_pointer (&pending, g_strfreev);
        }
    }
}

static gboolean
tick (gpointer data)
{
  gchar **c;

  answer_boxes ();
  if (!started)
    {
      /* the disks are read first */
      if (md_window_is_busy (window) || ++ticks < 5)
        return G_SOURCE_CONTINUE;
      started = TRUE;
    }
  if (pending != NULL || !idle ())
    {
      ticks = 0;
      return G_SOURCE_CONTINUE;
    }
  /* a moment of quiet between one thing and the next */
  if (++ticks < 4)
    return G_SOURCE_CONTINUE;
  ticks = 0;
  if (commands[at] == NULL)
    {
      g_application_quit (G_APPLICATION (app));
      return G_SOURCE_REMOVE;
    }

  c = g_strsplit (commands[at++], ":", -1);
  g_print ("DO %s\n", commands[at - 1]);
  if (strcmp (c[0], "select") == 0)
    {
      if (c[2] != NULL)
        {
          /* a name of a device has no ":" in it, a piece of NVMe neither */
          if (!md_window_select_piece (window, c[1], c[2]))
            {
              /* what comes next would be done on what was chosen before */
              g_print ("NO-SUCH-PIECE %s %s\n", c[1], c[2]);
              exit (1);
            }
        }
      else if (!md_window_select (window, c[1]))
        {
          g_print ("NO-SUCH-DISK %s\n", c[1]);
          exit (1);
        }
    }
  else if (strcmp (c[0], "copy") == 0)
    g_idle_add (activate_now, "copy");
  else if (strcmp (c[0], "shot") == 0)
    shot (window, c[1]);
  else if (strcmp (c[0], "refuse") == 0)
    refuse = TRUE;
  else if (strcmp (c[0], "stop") == 0)
    stop_after = atoi (c[1]) * 1000 / 150;
  else if (strcmp (c[0], "paste") == 0)
    {
      if (act ("paste"))
        pending = g_strdupv (c);
    }
  else if (strcmp (c[0], "new") == 0 && c[1] != NULL)
    {
      if (act ("new-partition"))
        pending = g_strdupv (c);
    }
  else if (strcmp (c[0], "edit") == 0 && c[1] != NULL)
    {
      if (act ("edit-partition"))
        pending = g_strdupv (c);
    }
  else if (strcmp (c[0], "delete") == 0)
    act ("delete-partition");
  else if (strcmp (c[0], "mount") == 0 || strcmp (c[0], "unmount") == 0 ||
           strcmp (c[0], "eject") == 0)
    act (c[0]);
  else if (strcmp (c[0], "image") == 0 && g_strv_length (c) >= 4)
    {
      pending = g_strdupv (c);
      g_idle_add (activate_now, "to-image");
    }
  else if (strcmp (c[0], "part-image") == 0 && g_strv_length (c) >= 4)
    {
      pending = g_strdupv (c);
      g_free (pending[0]);
      pending[0] = g_strdup ("image");
      g_idle_add (activate_now, "part-to-image");
    }
  else if (strcmp (c[0], "write") == 0)
    {
      MdJob *job = md_job_new (MD_IMAGE_TO_DISK);

      job->image = g_strdup (c[1]);
      job->target = g_strdup (md_window_selected (window));
      g_idle_add (start_now, job);
    }
  else if (strcmp (c[0], "convert") == 0 && g_strv_length (c) == 5)
    {
      MdJob *job = md_job_new (MD_IMAGE_TO_IMAGE);

      job->image = g_strdup (c[1]);
      job->dir = g_strdup (c[2]);
      job->name = g_strdup (c[3]);
      job->format = g_strdup (c[4]);
      g_idle_add (start_now, job);
    }
  else
    g_error ("not understood: %s", commands[at - 1]);
  g_strfreev (c);
  return G_SOURCE_CONTINUE;
}

static void
activate_app (GtkApplication *application, gpointer data)
{
  window = md_window_new (application);
  gtk_widget_show (window);
  g_timeout_add (150, tick, NULL);
}

int
main (int argc, char **argv)
{
  if (argc < 3)
    {
      g_printerr ("usage: gui-drive OUTPUT_DIR COMMAND...\n");
      return 2;
    }
  setvbuf (stdout, NULL, _IOLBF, 0);
  out_dir = argv[1];
  commands = argv + 2;
  g_mkdir_with_parents (out_dir, 0755);
  app = gtk_application_new (APP_ID, G_APPLICATION_NON_UNIQUE);
  g_signal_connect (app, "activate", G_CALLBACK (activate_app), NULL);
  g_application_run (G_APPLICATION (app), 1, argv);
  g_object_unref (app);
  return 0;
}
