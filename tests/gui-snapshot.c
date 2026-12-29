/* gui-snapshot.c - the real window, driven as a person would, with a picture
 * saved at the steps worth looking at. Run it with tests/gui-snapshot.sh,
 * which gives it a display nobody sees and a tool that only talks
 * (tests/fake-tool.sh): no disk is read or written.
 *
 *   gui-snapshot OUTPUT_DIR [LANGUAGE]
 *
 * The boxes are answered by a timer, as a person would, with a click on one
 * of their buttons. With FAKE_FAIL=list only the page of the failure is seen.
 */
#include <gtk/gtk.h>
#include <math.h>
#include <string.h>

#include "diskview.h"
#include "engine.h"
#include "i18n.h"
#include "settings.h"
#include "window.h"

static GtkApplication *app;
static GtkWidget      *window;
static const gchar    *out_dir;
static gint            failures;
static guint           step, ticks_in_step, seen_for;
static const gchar    *seen_name;
static const gchar    *first_language;

#define CHECK(cond) \
  G_STMT_START { \
    if (!(cond)) \
      { \
        g_printerr ("FAILED (step %u): %s\n", step, #cond); \
        failures++; \
      } \
  } G_STMT_END

/* ---- finding things ----------------------------------------------------- */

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

/* The box with that name, once it has been there for a few ticks: drawn,
 * and with its nested loop running. */
static GtkWidget *
seen (const gchar *name)
{
  GtkWidget *found = toplevel_named (name);

  if (found == NULL || seen_name != name)
    {
      seen_name = found != NULL ? name : NULL;
      seen_for = 0;
      return NULL;
    }
  return ++seen_for >= 3 ? found : NULL;
}

static void
find_type (GtkWidget *widget, gpointer data)
{
  gpointer *search = data;   /* [0] the type, [1] what was found */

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
  gpointer *search = data;   /* [0] the name, [1] what was found */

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

static gchar *
message_text (GtkWidget *dialog, gboolean secondary)
{
  gchar *text = NULL;

  g_object_get (dialog, secondary ? "secondary-text" : "text", &text, NULL);
  return text;
}

static gboolean
message_has (GtkWidget *dialog, gboolean secondary, const gchar *part)
{
  gchar   *text = message_text (dialog, secondary);
  gboolean has = text != NULL && strstr (text, part) != NULL;

  if (!has)
    g_printerr ("  the box says: %s\n", text != NULL ? text : "(nothing)");
  g_free (text);
  return has;
}

/* ---- pictures ----------------------------------------------------------- */

static void
shot (GtkWidget *widget, const gchar *name)
{
  gint             w, h;
  cairo_surface_t *surface;
  cairo_t         *cr;
  gchar           *path = g_build_filename (out_dir, name, NULL);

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
  cairo_set_source_rgb (cr, 0.5, 0.5, 0.5);
  cairo_paint (cr);
  gtk_widget_draw (widget, cr);
  CHECK (cairo_surface_write_to_png (surface, path) == CAIRO_STATUS_SUCCESS);
  cairo_destroy (cr);
  cairo_surface_destroy (surface);
  g_free (path);
}

/* ---- acting ------------------------------------------------------------- */

/* An action opens a box and waits in it: from an idle, so that the timer
 * that answers the box goes on. */
static gboolean
activate_now (gpointer name)
{
  g_action_group_activate_action (G_ACTION_GROUP (window), name, NULL);
  return G_SOURCE_REMOVE;
}

static gboolean
enabled (const gchar *name)
{
  return g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), name));
}

static void
activate (const gchar *name)
{
  g_idle_add (activate_now, (gpointer) name);
}

/* For what opens no box: done when this returns. */
static void
activate_at_once (const gchar *name)
{
  g_action_activate (g_action_map_lookup_action (G_ACTION_MAP (window), name), NULL);
}

static GtkWidget *
in_bar (const gchar *name)
{
  return named (gtk_window_get_titlebar (GTK_WINDOW (window)), name);
}

static void
set_language (const gchar *language)
{
  g_action_activate (g_action_map_lookup_action (G_ACTION_MAP (window), "language"),
                     g_variant_new_string (language));
}

/* TRUE when the window did something with it. */
static gboolean
press_escape (void)
{
  GdkEvent *event = gdk_event_new (GDK_KEY_PRESS);
  gboolean  used = FALSE;

  event->key.window = g_object_ref (gtk_widget_get_window (window));
  event->key.keyval = GDK_KEY_Escape;
  gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
  g_signal_emit_by_name (window, "key-press-event", event, &used);
  gdk_event_free (event);
  return used;
}

static gboolean
start_now (gpointer job)
{
  md_window_start (window, job);
  return G_SOURCE_REMOVE;
}

static void
next (void)
{
  step++;
  ticks_in_step = 0;
  seen_name = NULL;
  seen_for = 0;
}

/* The question of the tool, answered; `picture` may be NULL. */
static gboolean
answer_question (const gchar *picture, const gchar *must_say, gint response)
{
  GtkWidget *box = seen ("md-question");

  if (box == NULL)
    return FALSE;
  CHECK (message_has (box, TRUE, must_say));
  if (picture != NULL)
    shot (box, picture);
  gtk_dialog_response (GTK_DIALOG (box), response);
  return TRUE;
}

static gboolean
close_message (const gchar *picture, const gchar *title, const gchar *must_say)
{
  GtkWidget *box = seen ("md-message");

  if (box == NULL)
    return FALSE;
  CHECK (message_has (box, FALSE, title));
  if (must_say != NULL)
    CHECK (message_has (box, TRUE, must_say));
  if (picture != NULL)
    shot (box, picture);
  gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CLOSE);
  return TRUE;
}

static gboolean
idle (void)
{
  return !md_window_is_busy (window) && toplevel_named ("md-message") == NULL &&
         toplevel_named ("md-question") == NULL && toplevel_named ("md-progress") == NULL &&
         toplevel_named ("md-new-partition") == NULL &&
         toplevel_named ("md-edit-partition") == NULL;
}

static gboolean fails_from_the_start;

/* What the mouse does on a widget, as the server would tell it. */
static void
mouse (GtkWidget *widget, GdkEventType type, gdouble x, gdouble y)
{
  GdkEvent *event = gdk_event_new (type);
  GdkSeat  *seat = gdk_display_get_default_seat (gtk_widget_get_display (widget));

  if (type == GDK_MOTION_NOTIFY)
    {
      event->motion.window = g_object_ref (gtk_widget_get_window (widget));
      event->motion.x = x;
      event->motion.y = y;
    }
  else
    {
      event->button.window = g_object_ref (gtk_widget_get_window (widget));
      event->button.x = x;
      event->button.y = y;
      event->button.button = 1;
    }
  gdk_event_set_device (event, gdk_seat_get_pointer (seat));
  gtk_widget_event (widget, event);
  gdk_event_free (event);
}

static gboolean
tick (gpointer data)
{
  GtkWidget *box, *inner;

  if (++ticks_in_step > 400)
    {
      g_printerr ("FAILED: step %u never came\n", step);
      failures++;
      g_application_quit (G_APPLICATION (app));
      return G_SOURCE_REMOVE;
    }

  /* the run that begins with a list that fails, not the step that makes it
   * fail on the way: that one went out here, and its checks were never made */
  if (fails_from_the_start)
    {
      if (md_window_is_busy (window) || ticks_in_step < 5)
        return G_SOURCE_CONTINUE;
      CHECK (!md_window_select (window, "/dev/sda"));
      shot (window, "20-cannot-read.png");
      g_application_quit (G_APPLICATION (app));
      return G_SOURCE_REMOVE;
    }

  switch (step)
    {
    case 0:     /* the disks are read */
      if (md_window_is_busy (window) || ticks_in_step < 5)
        break;
      CHECK (md_window_selected (window) == NULL);
      CHECK (!md_window_select (window, "/dev/nothing"));
      shot (window, "01-disks.png");
      CHECK (md_window_select (window, "/dev/sda"));
      CHECK (g_strcmp0 (md_window_selected (window), "/dev/sda") == 0);
      activate ("copy");
      next ();
      break;
    case 1:     /* a disk is copied: the others say what a paste would do */
      if (ticks_in_step < 3)
        break;
      CHECK (md_window_select (window, "/dev/sdb"));
      next ();
      break;
    case 2:
      if (ticks_in_step < 3)
        break;
      shot (window, "02-copied.png");
      activate ("paste");
      next ();
      break;
    case 3:     /* the box of the paste: on a smaller disk, by partition only */
      if ((box = seen ("md-paste")) == NULL)
        break;
      shot (box, "03-paste-smaller.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 4:     /* the question of the tool, with its own words */
      if (answer_question ("04-question.png", "EVERYTHING on /dev/sdb will be destroyed",
                           GTK_RESPONSE_YES))
        next ();
      break;
    case 5:     /* the work, half way */
      if ((box = toplevel_named ("md-progress")) == NULL ||
          (inner = inside (box, GTK_TYPE_PROGRESS_BAR)) == NULL ||
          gtk_progress_bar_get_fraction (GTK_PROGRESS_BAR (inner)) < 0.4)
        break;
      shot (box, "05-progress.png");
      next ();
      break;
    case 6:
      if (close_message ("06-done.png", _("Done"), "is now on /dev/sdb"))
        next ();
      break;
    case 7:     /* a disk too small: nothing to continue with */
      if (!idle ())
        break;
      /* the disks were read again: what was copied is still copied */
      CHECK (md_window_select (window, "/dev/sdc"));
      activate ("paste");
      next ();
      break;
    case 8:
      if ((box = seen ("md-paste")) == NULL)
        break;
      shot (box, "07-paste-too-small.png");
      /* the tool was asked, and said no: its reason is shown */
      CHECK (named (box, "md-fit-refused") != NULL && named (box, "md-fit-note") == NULL);
      CHECK (strstr (gtk_label_get_text (GTK_LABEL (named (box, "md-fit-refused"))),
                     "/dev/sda needs 21GB") != NULL);
      inner = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      CHECK (!gtk_widget_get_sensitive (inner));
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CANCEL);
      next ();
      break;
    case 9:     /* the disk of the running system is not written */
      if (!idle () || toplevel_named ("md-paste") != NULL)
        break;
      CHECK (md_window_select (window, "/dev/nvme0n1"));
      activate ("paste");
      next ();
      break;
    case 10:
      if (close_message ("08-system-disk.png", _("That disk cannot be written"), NULL))
        next ();
      break;
    case 11:    /* an image of a disk: the name follows the format */
      if (!idle ())
        break;
      CHECK (md_window_select (window, "/dev/sda"));
      activate ("to-image");
      next ();
      break;
    case 12:
      if ((box = seen ("md-image")) == NULL)
        break;
      {
        GtkWidget *combo = inside (box, GTK_TYPE_COMBO_BOX_TEXT);
        GtkWidget *entry = inside (box, GTK_TYPE_ENTRY);
        GtkWidget *folder = inside (box, GTK_TYPE_FILE_CHOOSER_BUTTON);

        CHECK (g_str_has_suffix (gtk_entry_get_text (GTK_ENTRY (entry)), ".qcow2"));
        gtk_combo_box_set_active (GTK_COMBO_BOX (combo), 1);
        CHECK (g_str_has_suffix (gtk_entry_get_text (GTK_ENTRY (entry)), ".vhd"));
        CHECK (strstr (gtk_entry_get_text (GTK_ENTRY (entry)), "qcow2") == NULL);
        gtk_entry_set_text (GTK_ENTRY (entry), "borea.vhd");
        gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (folder), g_get_tmp_dir ());
      }
      next ();
      break;
    case 13:
      if ((box = seen ("md-image")) == NULL || ticks_in_step < 6)
        break;
      shot (box, "09-image.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 14:
      if (answer_question ("10-image-question.png", "borea.vhd (vpc)", GTK_RESPONSE_YES))
        next ();
      break;
    case 15:
      if (close_message (NULL, _("Done"), "borea.vhd"))
        next ();
      break;
    case 16:    /* an image on a disk; a no to the question writes nothing */
      if (!idle ())
        break;
      {
        MdJob *job = md_job_new (MD_IMAGE_TO_DISK);

        job->image = g_strdup ("/images/borea.vhd");
        job->target = g_strdup ("/dev/sdd");
        g_idle_add (start_now, job);
      }
      next ();
      break;
    case 17:
      if (answer_question (NULL, "Image: /images/borea.vhd", GTK_RESPONSE_CANCEL))
        next ();
      break;
    case 18:    /* nothing follows a no: no box, no work */
      if (ticks_in_step < 10)
        break;
      CHECK (idle ());
      g_setenv ("FAKE_FAIL", "copy", TRUE);
      {
        MdJob *job = md_job_new (MD_IMAGE_TO_DISK);

        job->image = g_strdup ("/images/borea.vhd");
        job->target = g_strdup ("/dev/sdd");
        g_idle_add (start_now, job);
      }
      next ();
      break;
    case 19:    /* a copy that fails says so with the words of the tool */
      if (answer_question (NULL, "/dev/sdd", GTK_RESPONSE_YES))
        next ();
      break;
    case 20:
      if (close_message ("11-failed.png", "Clone failed", "stopped with an error at 40%"))
        {
          g_unsetenv ("FAKE_FAIL");
          next ();
        }
      break;
    case 21:    /* a long work, stopped with its button */
      if (!idle ())
        break;
      g_setenv ("FAKE_SPEED", "0.25", TRUE);
      {
        MdJob *job = md_job_new (MD_DISK_TO_DISK);

        job->source = g_strdup ("/dev/sda");
        job->target = g_strdup ("/dev/sdd");
        g_idle_add (start_now, job);
      }
      next ();
      break;
    case 22:
      if (answer_question (NULL, "/dev/sdd", GTK_RESPONSE_YES))
        next ();
      break;
    case 23:
      if ((box = toplevel_named ("md-progress")) == NULL ||
          (inner = inside (box, GTK_TYPE_PROGRESS_BAR)) == NULL ||
          gtk_progress_bar_get_fraction (GTK_PROGRESS_BAR (inner)) < 0.1)
        break;
      /* closing its window does not leave the work alone */
      gtk_window_close (GTK_WINDOW (box));
      inner = inside (box, GTK_TYPE_BUTTON_BOX);
      inner = inside (inner, GTK_TYPE_BUTTON);
      CHECK (gtk_widget_get_sensitive (inner));
      gtk_button_clicked (GTK_BUTTON (inner));
      CHECK (!gtk_widget_get_sensitive (inner));
      next ();
      break;
    case 24:
      if (close_message ("12-stopped.png", "Stopped", NULL))
        next ();
      break;
    case 25:
      if (!idle ())
        break;
      CHECK (ticks_in_step < 40);   /* it stopped soon, not at the end */
      shot (window, "13-after.png");
      g_setenv ("FAKE_SPEED", "0.02", TRUE);
      /* one partition, copied alone */
      CHECK (!md_window_select_piece (window, "/dev/sda", "/dev/sdb1"));
      CHECK (!md_window_select_piece (window, "/dev/sda", "free2"));
      CHECK (md_window_select_piece (window, "/dev/sda", "/dev/sda2"));
      activate ("copy");
      next ();
      break;
    case 26:    /* each disk says if it has room; free space is chosen */
      if (ticks_in_step < 3)
        break;
      CHECK (md_window_select_piece (window, "/dev/sdd", "free"));
      next ();
      break;
    case 27:
      if (ticks_in_step < 3)
        break;
      shot (window, "14-partition-copied.png");
      activate ("paste");
      next ();
      break;
    case 28:    /* the box: the disk as it will be, the size, the identifiers */
      if ((box = seen ("md-paste-partition")) == NULL)
        break;
      CHECK (gtk_widget_get_sensitive (named (box, "md-keep")));
      CHECK (gtk_widget_get_sensitive (named (box, "md-grow")));
      shot (box, "15-paste-partition.png");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (named (box, "md-grow")), TRUE);
      next ();
      break;
    case 29:
      if ((box = seen ("md-paste-partition")) == NULL || ticks_in_step < 3)
        break;
      shot (box, "16-paste-partition-grown.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 30:
      if (answer_question ("17-partition-question.png",
                           "Copy /dev/sda2 into the free space of /dev/sdd?\n\nA new partition, as large as that space, is made from byte 0.",
                           GTK_RESPONSE_YES))
        next ();
      break;
    case 31:
      if (close_message (NULL, _("Done"), "PARTITION PASTED"))
        next ();
      break;
    case 32:    /* a free space too small: nothing to continue with */
      if (!idle () || toplevel_named ("md-paste-partition") != NULL)
        break;
      CHECK (md_window_select_piece (window, "/dev/sdc", "free"));
      activate ("paste");
      next ();
      break;
    case 33:
      if ((box = seen ("md-paste-partition")) == NULL)
        break;
      shot (box, "18-partition-too-large.png");
      inner = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      CHECK (!gtk_widget_get_sensitive (inner));
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_CANCEL);
      next ();
      break;
    case 34:    /* a disk chosen whole, its free space smaller than the partition:
                 * the tool measures it, and it fits when made smaller */
      if (!idle () || toplevel_named ("md-paste-partition") != NULL)
        break;
      CHECK (md_window_select (window, "/dev/sdb"));
      activate ("paste");
      next ();
      break;
    case 35:
      if ((box = seen ("md-paste-partition")) == NULL || ticks_in_step < 3)
        break;
      CHECK (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (named (box, "md-grow"))));
      inner = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      CHECK (gtk_widget_get_sensitive (inner));
      shot (box, "19-partition-made-smaller.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      step = 100;
      ticks_in_step = 0;
      break;
    case 100:   /* and the tool is asked for all that space, and says it is made smaller */
      if (answer_question (NULL, "The copy is made SMALLER than /dev/sda2", GTK_RESPONSE_CANCEL))
        {
          step = 36;
          ticks_in_step = 0;
        }
      break;
    case 36:    /* on its own disk: never with the same identifiers */
      if (!idle ())
        break;
      CHECK (md_window_select (window, "/dev/sda"));
      activate ("paste");
      next ();
      break;
    case 37:
      if ((box = seen ("md-paste-partition")) == NULL)
        break;
      CHECK (!gtk_widget_get_sensitive (named (box, "md-keep")));
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 38:
      if (answer_question (NULL, "into the free space of /dev/sda?", GTK_RESPONSE_CANCEL))
        next ();
      break;
    case 39:    /* free space has nothing to copy */
      if (!idle () || ticks_in_step < 4)
        break;
      CHECK (md_window_select_piece (window, "/dev/sda", "free"));
      activate ("copy");
      next ();
      break;
    case 40:
      if (close_message (NULL, _("Free space has nothing to copy"), NULL))
        next ();
      break;
    case 41:    /* the disk of the system, and a disk in use */
      if (!idle ())
        break;
      CHECK (md_window_select (window, "/dev/nvme0n1"));
      activate ("paste");
      next ();
      break;
    case 42:
      if (close_message (NULL, _("That disk cannot be written"), NULL))
        next ();
      break;
    case 43:    /* a partition mounted: by udisks, then the disks are read again */
      if (!idle ())
        break;
      CHECK (md_window_select_piece (window, "/dev/sdc", "/dev/sdc1"));
      CHECK (enabled ("mount") && !enabled ("unmount"));
      activate ("mount");
      next ();
      break;
    case 44:
      if (!idle () || ticks_in_step < 4)
        break;
      CHECK (md_window_select_piece (window, "/dev/sdc", "/dev/sdc1"));
      CHECK (!enabled ("mount") && enabled ("unmount"));
      /* a disk with something mounted is not changed */
      CHECK (md_window_select_piece (window, "/dev/sdc", "free"));
      CHECK (enabled ("new-partition") && !enabled ("delete-partition"));
      activate ("new-partition");
      next ();
      break;
    case 45:
      if (close_message ("21-in-use.png", _("That disk is in use"), "/media/tester/FOTO"))
        next ();
      break;
    case 46:
      if (!idle ())
        break;
      CHECK (md_window_select_piece (window, "/dev/sdc", "/dev/sdc1"));
      activate ("unmount");
      next ();
      break;
    case 47:    /* a new partition in the free space */
      if (!idle () || ticks_in_step < 4)
        break;
      CHECK (md_window_select_piece (window, "/dev/sdc", "free"));
      activate ("new-partition");
      next ();
      break;
    case 48:
      if ((box = seen ("md-new-partition")) == NULL)
        break;
      gtk_combo_box_set_active (GTK_COMBO_BOX (inside (box, GTK_TYPE_COMBO_BOX_TEXT)), 1);
      gtk_entry_set_text (GTK_ENTRY (named (box, "md-label")), "Data");
      next ();
      break;
    case 49:
      if ((box = seen ("md-new-partition")) == NULL || ticks_in_step < 3)
        break;
      {
        /* the size with the mouse: pressed in the middle of the room it is
         * half of it, dragged to its end all of it, and then let go */
        GtkWidget *view = inside (box, GTK_TYPE_DRAWING_AREA);
        GtkSpinButton *size = GTK_SPIN_BUTTON (named (box, "md-size"));
        gdouble left, edge, right, middle, low, most, half;

        gtk_spin_button_get_range (size, &low, &most);
        CHECK (md_disk_view_piece_span (view, &left, &edge, &right, &middle) && right > left);
        CHECK (gtk_spin_button_get_value (size) == most && edge == right);
        mouse (view, GDK_BUTTON_PRESS, (left + right) / 2, middle);
        half = gtk_spin_button_get_value (size);
        CHECK (half > most * 0.45 && half < most * 0.55);
        CHECK (md_disk_view_piece_span (view, &left, &edge, &right, &middle) &&
               fabs (edge - (left + right) / 2) < 4);
        shot (box, "22-new-partition-dragged.png");
        mouse (view, GDK_MOTION_NOTIFY, left + (right - left) / 4, middle);
        CHECK (gtk_spin_button_get_value (size) < half);
        mouse (view, GDK_MOTION_NOTIFY, right + 40, middle);
        CHECK (gtk_spin_button_get_value (size) == most);
        mouse (view, GDK_BUTTON_RELEASE, right, middle);
        /* let go, moving the pointer changes nothing */
        mouse (view, GDK_MOTION_NOTIFY, left + 5, middle);
        CHECK (gtk_spin_button_get_value (size) == most);
      }
      shot (box, "22-new-partition.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 50:
      if (answer_question ("23-new-question.png", "with a new ntfs filesystem named 'Data'",
                           GTK_RESPONSE_YES))
        next ();
      break;
    case 51:
      if (close_message (NULL, _("Done"), "PARTITION MADE"))
        next ();
      break;
    case 52:    /* the label of one changed: only what was changed is told */
      if (!idle ())
        break;
      CHECK (md_window_select_piece (window, "/dev/sda", "/dev/sda2"));
      activate ("edit-partition");
      next ();
      break;
    case 53:
      if ((box = seen ("md-edit-partition")) == NULL)
        break;
      CHECK (g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (named (box, "md-label"))), "ROOT") == 0);
      CHECK (g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (named (box, "md-name"))), "root of Borea") == 0);
      gtk_entry_set_text (GTK_ENTRY (named (box, "md-label")), "archive");
      shot (box, "24-edit-partition.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 54:
      if (answer_question (NULL, "Label of the filesystem: -> 'archive'\n\nName of the partition: -> ''",
                           GTK_RESPONSE_YES))
        next ();
      break;
    case 55:
      if (close_message (NULL, _("Done"), "PARTITION CHANGED"))
        next ();
      break;
    case 56:    /* one deleted: the question is of the tool, and a no deletes nothing */
      if (!idle ())
        break;
      CHECK (md_window_select_piece (window, "/dev/sdb", "/dev/sdb3"));
      activate ("delete-partition");
      next ();
      break;
    case 57:
      if (answer_question ("25-delete-question.png", "DELETE /dev/sdb3?", GTK_RESPONSE_CANCEL))
        next ();
      break;
    case 58:    /* the stick disconnected: it is no longer shown */
      if (!idle () || ticks_in_step < 6)
        break;
      CHECK (md_window_select (window, "/dev/nvme0n1"));
      CHECK (!enabled ("eject") && !gtk_widget_get_visible (in_bar ("md-eject")));
      /* nor one inside the computer, though the system is not on it */
      CHECK (md_window_select (window, "/dev/sda"));
      CHECK (!enabled ("eject") && !gtk_widget_get_visible (in_bar ("md-eject")));
      CHECK (md_window_select (window, "/dev/sdc"));
      CHECK (enabled ("eject") && !enabled ("mount") && !enabled ("delete-partition"));
      /* a disk that can be unplugged has its button in the bar, and that is what is pressed */
      CHECK (gtk_widget_get_visible (in_bar ("md-eject")));
      /* while the disks were read, the page said which one: the last, now */
      if (strstr (md_window_reading (window), "/dev/sdd") == NULL)
        g_printerr ("the page of the reading says: %s\n", md_window_reading (window));
      CHECK (strstr (md_window_reading (window), "/dev/sdd") != NULL);
      shot (window, "25-eject-button.png");
      gtk_button_clicked (GTK_BUTTON (in_bar ("md-eject")));
      next ();
      break;
    case 59:
      if (!idle () || ticks_in_step < 4)
        break;
      CHECK (!md_window_select (window, "/dev/sdc"));
      shot (window, "26-after-disconnect.png");
      /* the two menus of the bar, with what can be chosen for a partition */
      CHECK (md_window_select_piece (window, "/dev/sdb", "/dev/sdb3"));
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (named (gtk_window_get_titlebar (GTK_WINDOW (window)), "md-menu-partition")), TRUE);
      next ();
      break;
    case 60:
      if (ticks_in_step < 5)
        break;
      shot (window, "27-menu-partition.png");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (named (gtk_window_get_titlebar (GTK_WINDOW (window)), "md-menu-partition")), FALSE);
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (named (gtk_window_get_titlebar (GTK_WINDOW (window)), "md-menu-disk")), TRUE);
      next ();
      break;
    case 61:
      if (ticks_in_step < 5)
        break;
      shot (window, "28-menu-disk.png");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (named (gtk_window_get_titlebar (GTK_WINDOW (window)), "md-menu-disk")), FALSE);
      /* a disk on a smaller one: the tool says how the partitions can stand */
      CHECK (md_window_select (window, "/dev/nvme0n1"));
      activate ("copy-disk");
      next ();
      break;
    case 62:
      if (ticks_in_step < 3)
        break;
      CHECK (md_window_select (window, "/dev/sda"));
      shot (window, "29-copied-large.png");
      activate ("paste");
      next ();
      break;
    case 63:
      if ((box = seen ("md-paste")) == NULL)
        break;
      shot (box, "30-paste-made-smaller.png");
      CHECK (named (box, "md-fit-note") != NULL && named (box, "md-fit-refused") == NULL);
      CHECK (strstr (gtk_label_get_text (GTK_LABEL (named (box, "md-fit-note"))), "nvme0n1p2") != NULL);
      CHECK (strstr (gtk_label_get_text (GTK_LABEL (named (box, "md-fit-note"))), "400 GB") != NULL);
      CHECK (strstr (gtk_label_get_text (GTK_LABEL (named (box, "md-fit-note"))), "233 GB") != NULL);
      inner = gtk_dialog_get_widget_for_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      CHECK (gtk_widget_get_sensitive (inner));
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 64:
      if (answer_question (NULL, "EVERYTHING on /dev/sda will be destroyed", GTK_RESPONSE_YES))
        next ();
      break;
    case 65:
      if (close_message (NULL, _("Done"), "is now on /dev/sda"))
        next ();
      break;
    case 66:    /* a copy called off: from the button, then with Esc */
      if (!idle ())
        break;
      CHECK (md_window_select_piece (window, "/dev/sda", "/dev/sda2"));
      activate_at_once ("copy");
      CHECK (gtk_widget_get_visible (in_bar ("md-forget")) && enabled ("paste"));
      next ();
      break;
    case 67:
      if (ticks_in_step < 3)
        break;
      shot (window, "31-copied-can-be-cancelled.png");
      gtk_button_clicked (GTK_BUTTON (in_bar ("md-forget")));
      CHECK (!gtk_widget_get_visible (in_bar ("md-forget")) && !enabled ("paste") && !enabled ("forget"));
      activate_at_once ("copy-disk");
      CHECK (enabled ("paste"));
      CHECK (press_escape ());
      CHECK (!enabled ("paste") && !gtk_widget_get_visible (in_bar ("md-forget")));
      CHECK (!press_escape ());
      /* while the disks are read, too */
      activate_at_once ("copy-disk");
      md_window_refresh (window);
      CHECK (md_window_is_busy (window) && enabled ("forget"));
      CHECK (press_escape ());
      CHECK (!enabled ("forget"));
      next ();
      break;
    case 68:
      if (!idle ())
        break;
      CHECK (!enabled ("paste"));
      /* an image of a partition alone; not of one that is mounted */
      CHECK (md_window_select_piece (window, "/dev/nvme0n1", "/dev/nvme0n1p2"));
      activate ("part-to-image");
      next ();
      break;
    case 69:
      if (!close_message (NULL, _("That partition is in use"), "/dev/nvme0n1p2"))
        break;
      CHECK (md_window_select_piece (window, "/dev/sda", "free"));
      CHECK (!enabled ("part-to-image"));
      CHECK (md_window_select_piece (window, "/dev/sda", "/dev/sda2"));
      activate ("part-to-image");
      next ();
      break;
    case 70:
      if ((box = seen ("md-image")) == NULL)
        break;
      CHECK (g_str_has_prefix (gtk_entry_get_text (GTK_ENTRY (inside (box, GTK_TYPE_ENTRY))), "sda2_"));
      CHECK (inside (box, GTK_TYPE_RADIO_BUTTON) == NULL);
      gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (inside (box, GTK_TYPE_FILE_CHOOSER_BUTTON)), g_get_tmp_dir ());
      next ();
      break;
    case 71:
      if ((box = seen ("md-image")) == NULL || ticks_in_step < 6)
        break;
      shot (box, "32-image-of-partition.png");
      gtk_dialog_response (GTK_DIALOG (box), GTK_RESPONSE_OK);
      next ();
      break;
    case 72:
      if (answer_question (NULL, "Source: /dev/sda2\n", GTK_RESPONSE_YES))
        next ();
      break;
    case 73:
      if (close_message (NULL, _("Done"), "sda2_"))
        next ();
      break;
    case 74:    /* the other language, and back: the words change, what is chosen stays */
      if (!idle ())
        break;
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (in_bar ("md-menu-more")), TRUE);
      next ();
      break;
    case 75:
      if (ticks_in_step < 5)
        break;
      shot (window, "33-menu-language.png");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (in_bar ("md-menu-more")), FALSE);
      first_language = md_language_get ();
      /* the one it speaks already, chosen: written down, nothing made again */
      set_language (first_language);
      CHECK (strcmp (md_settings_language (), first_language) == 0 && !md_window_is_busy (window));
      CHECK (md_window_select_piece (window, "/dev/sda", "/dev/sda2"));
      set_language (strcmp (first_language, "it") == 0 ? "en" : "it");
      /* until it is made again nothing else is started, not even a reading of the disks */
      CHECK (md_window_is_busy (window));
      g_action_activate (g_action_map_lookup_action (G_ACTION_MAP (window), "refresh"), NULL);
      next ();
      break;
    case 76:
      if (!idle () || ticks_in_step < 4)
        break;
      CHECK (strcmp (md_language_get (), first_language) != 0);
      CHECK (strcmp (md_settings_language (), md_language_get ()) == 0);
      CHECK (g_strcmp0 (gtk_label_get_text (GTK_LABEL (inside (in_bar ("md-menu-disk"), GTK_TYPE_LABEL))),
                        strcmp (md_language_get (), "it") == 0 ? "Disco" : "Disk") == 0);
      CHECK (g_strcmp0 (md_window_selected (window), "/dev/sda") == 0 && enabled ("part-to-image"));
      shot (window, "34-other-language.png");
      /* back, as with the mouse: from the menu, that is still open */
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (in_bar ("md-menu-more")), TRUE);
      CHECK (gtk_grab_get_current () != NULL);
      set_language (first_language);
      next ();
      break;
    case 77:    /* another disk comes under the name of the one that was chosen */
      if (!idle ())
        break;
      /* the menu is gone, and it does not keep the mouse for itself */
      CHECK (strcmp (md_language_get (), first_language) == 0);
      CHECK (gtk_grab_get_current () == NULL);
      CHECK (md_window_select_piece (window, "/dev/sdb", "/dev/sdb3"));
      CHECK (g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), "delete-partition")));
      g_setenv ("FAKE_SWAP", "S9ANOTHER050", TRUE);
      md_window_refresh (window);
      next ();
      break;
    case 78:
      if (!idle () || ticks_in_step < 3)
        break;
      /* it is not the disk that was chosen: nothing is chosen any more */
      CHECK (md_window_selected (window) == NULL);
      CHECK (!g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), "delete-partition")));
      /* the disks cannot be read any more: nothing of what was known is acted on */
      CHECK (md_window_select_piece (window, "/dev/sdb", "/dev/sdb3"));
      g_setenv ("FAKE_FAIL", "list", TRUE);
      md_window_refresh (window);
      next ();
      break;
    case 79:
      if (!idle () || ticks_in_step < 3)
        break;
      CHECK (md_window_selected (window) == NULL);
      CHECK (!md_window_select (window, "/dev/sdb"));
      CHECK (!g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), "delete-partition")));
      CHECK (!g_action_get_enabled (g_action_map_lookup_action (G_ACTION_MAP (window), "paste")));
      /* the disks are read again from nothing, and the last one is slow to
       * come: those that came are shown meanwhile */
      g_unsetenv ("FAKE_FAIL");
      g_unsetenv ("FAKE_SWAP");
      g_setenv ("FAKE_SLOW", "1.5", TRUE);
      md_window_refresh (window);
      next ();
      break;
    case 80:
      if (ticks_in_step < 7)
        break;
      CHECK (md_window_is_busy (window));
      CHECK (md_window_select (window, "/dev/sdb"));
      CHECK (!md_window_select (window, "/dev/sdd"));
      CHECK (strstr (md_window_reading (window), "/dev/sdd") != NULL);
      shot (window, "35-disks-as-they-come.png");
      g_unsetenv ("FAKE_SLOW");
      next ();
      break;
    case 81:    /* "Information" on a partition that has no filesystem */
      if (!idle () || ticks_in_step < 3)
        break;
      CHECK (md_window_select (window, "/dev/sdd"));
      CHECK (md_window_select_piece (window, "/dev/sdb", "/dev/sdb2"));
      CHECK (enabled ("information") && enabled ("information-disk"));
      activate ("information");
      next ();
      break;
    case 82:
      {
        GtkWidget *box = ticks_in_step >= 4 ? seen ("md-information") : NULL;

        if (box == NULL)
          break;
        shot (box, "36-information-partition.png");
        gtk_widget_destroy (box);
        activate ("information-disk");
        next ();
      }
      break;
    case 83:
      {
        GtkWidget *box = ticks_in_step >= 6 ? toplevel_named ("md-information") : NULL;

        if (box == NULL)
          break;
        shot (box, "37-information-disk.png");
        /* the disks are read again: the box drew one of those, and goes */
        md_window_refresh (window);
        next ();
      }
      break;
    case 84:
      if (!idle () || ticks_in_step < 3)
        break;
      CHECK (toplevel_named ("md-information") == NULL);
      g_application_quit (G_APPLICATION (app));
      return G_SOURCE_REMOVE;
    }
  return G_SOURCE_CONTINUE;
}

static void
activate_app (GtkApplication *application, gpointer data)
{
  window = md_window_new (application);
  gtk_widget_show (window);
  g_timeout_add (100, tick, NULL);
}

int
main (int argc, char **argv)
{
  if (argc < 2 || g_getenv ("MANZOLO_DISKS_HELPER") == NULL)
    {
      g_printerr ("usage: MANZOLO_DISKS_HELPER=tests/fake-tool.sh gui-snapshot OUTPUT_DIR [LANGUAGE]\n");
      return 2;
    }
  fails_from_the_start = g_strcmp0 (g_getenv ("FAKE_FAIL"), "list") == 0;
  out_dir = argv[1];
  if (argc > 2)
    md_language_set (argv[2]);
  g_mkdir_with_parents (out_dir, 0755);

  app = gtk_application_new (APP_ID, G_APPLICATION_NON_UNIQUE);
  g_signal_connect (app, "activate", G_CALLBACK (activate_app), NULL);
  g_application_run (G_APPLICATION (app), 1, argv);
  g_object_unref (app);
  if (failures > 0)
    g_printerr ("%d check(s) failed\n", failures);
  return failures > 0 ? 1 : 0;
}
