/* window.c - see window.h. */
#include "window.h"

#include <math.h>
#include <string.h>

#include "diskview.h"
#include "i18n.h"
#include "settings.h"
#include "model.h"

typedef struct _Flow Flow;

typedef struct {
  GtkWidget *window;
  GtkWidget *list;          /* the box of the disk views */
  GtkWidget *status;        /* the line at the bottom */
  GtkWidget *stack;         /* "disks", "reading", "nothing" */
  GtkWidget *nothing_label;
  GtkWidget *reading_label;   /* which disk, which partition is being read */
  GtkWidget *information;     /* the window of "Information", while it is open */
  GtkWidget *more_label;      /* the same, under the disks that came already */
  GString   *coming;          /* the list as it comes, the first time */
  gsize      shown;           /* how much of it is in the list already */
  GtkWidget *header;        /* the bar at the top */
  GtkWidget *forget;        /* its button that calls a copy off */
  GtkWidget *eject;         /* the button for a disk that can be unplugged, shown when one is chosen */
  guint      rebuild;       /* the window is about to be made again: or 0 */
  GPtrArray *disks;         /* of MdDisk, or NULL before the first reading */
  GtkWidget *menu;          /* the one of the right button, open or not */
  gchar     *selected;      /* the name of a disk */
  gint64     selected_at;   /* the piece of it that is chosen, by the byte it
                             * begins at; -1: the disk as a whole */
  gchar     *copied;        /* the name of the disk that was copied */
  gchar     *copied_serial; /* and what tells it from another with its name */
  gchar     *copied_part;   /* the partition of it that was copied; NULL: all */
  guint64    copied_part_start, copied_part_size;
  MdRun     *listing;
  Flow      *flow;          /* the work in course, or NULL */
  gpointer   chore;         /* mounting, unmounting, disconnecting: or NULL */
  MdRun     *planning;      /* the tool is asked how a disk fits: or NULL */
  /* what was chosen, to know it again after the disks are read anew: a name
   * such as /dev/sdb can be another disk by then */
  gchar     *selected_serial;
  guint64    selected_size, selected_piece_size;
  gchar     *selected_part;
  gchar     *plan_source, *plan_target;
  MdSegment  plan_space;    /* the free space a partition is measured for */
  gchar     *after;         /* what the line at the bottom says after the next
                             * reading of the disks */
} Window;

/* One thing asked to the tool, from its first question to its end. */
struct _Flow {
  Window    *w;
  MdJob     *job;
  MdRun     *run;
  GtkWidget *dialog, *bar, *line, *log, *stop;
  guint      pulse, show, again;
  gboolean   measured;      /* the tool said how far it is */
  gchar     *message_title, *message_text;   /* the last thing it said */
  gchar     *token, *question_title, *question_text;
};

static void flow_run (Flow *flow);
static void update_views (Window *w);

static Window *
state_of (GtkWidget *window)
{
  return g_object_get_data (G_OBJECT (window), "md-window");
}

static void
set_status (Window *w, const gchar *text)
{
  gtk_label_set_text (GTK_LABEL (w->status), text);
}

static void
say (Window *w, GtkMessageType type, const gchar *title, const gchar *text)
{
  GtkWidget *dialog = gtk_message_dialog_new (GTK_WINDOW (w->window),
                                              GTK_DIALOG_MODAL, type,
                                              GTK_BUTTONS_CLOSE, "%s", title);

  if (text != NULL)
    gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog),
                                              "%s", text);
  gtk_widget_set_name (dialog, "md-message");
  /* the words of the tool come in lines of their own: room for them */
  gtk_widget_set_size_request (dialog, 520, -1);
  gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
}

static MdDisk *
disk_named (Window *w, const gchar *name)
{
  return md_disks_find (w->disks, name);
}

/* Nothing is copied any more. No disk is concerned: a copy is only a choice
 * until it is pasted. */
static void
forget_copied (Window *w)
{
  g_clear_pointer (&w->copied, g_free);
  g_clear_pointer (&w->copied_serial, g_free);
  g_clear_pointer (&w->copied_part, g_free);
}

/* The disk that was copied whole, if it is still the one it was. */
static MdDisk *
copied_disk (Window *w)
{
  MdDisk *disk = disk_named (w, w->copied);

  if (w->copied_part != NULL ||
      (disk != NULL && g_strcmp0 (disk->serial, w->copied_serial) != 0))
    disk = NULL;
  return disk;
}

/* The partition that was copied, if it is still where and what it was; the
 * disk it is on in `on`. */
static const MdPartition *
copied_partition (Window *w, MdDisk **on)
{
  MdDisk *disk = disk_named (w, w->copied);
  guint   i;

  if (w->copied_part == NULL || disk == NULL ||
      g_strcmp0 (disk->serial, w->copied_serial) != 0)
    return NULL;
  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);

      if (strcmp (p->name, w->copied_part) == 0 &&
          p->start == w->copied_part_start && p->size == w->copied_part_size)
        {
          if (on != NULL)
            *on = disk;
          return p;
        }
    }
  return NULL;
}

/* The piece of the disk that is chosen, in `piece`; FALSE: none of it. */
/* What the tool makes smaller on a copy, or makes again (a swap area; a FAT,
 * an exFAT or an XFS, whose files it copies to a new one). It measures the
 * rest: this only says whether it is worth asking. */
static gboolean
can_shrink (const MdPartition *part)
{
  return part->type != NULL &&
         (g_str_has_prefix (part->type, "ext") || g_strcmp0 (part->type, "ntfs") == 0 ||
          g_strcmp0 (part->type, "swap") == 0 || g_strcmp0 (part->type, "vfat") == 0 ||
          g_strcmp0 (part->type, "exfat") == 0 || g_strcmp0 (part->type, "xfs") == 0);
}

static gboolean
chosen_piece (Window *w, const MdDisk *disk, MdSegment *piece)
{
  GArray  *segments;
  gboolean found = FALSE;
  guint    i;

  if (disk == NULL || w->selected_at < 0 || g_strcmp0 (disk->name, w->selected) != 0)
    return FALSE;
  segments = md_disk_segments (disk);
  for (i = 0; i < segments->len && !found; i++)
    if (g_array_index (segments, MdSegment, i).start == (guint64) w->selected_at)
      {
        *piece = g_array_index (segments, MdSegment, i);
        found = TRUE;
      }
  g_array_unref (segments);
  return found;
}

/* A partition of the disk that is mounted, or NULL. */
static const MdPartition *
mounted_on (const MdDisk *disk)
{
  guint i;

  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);

      if (p->mount != NULL)
        return p;
    }
  return NULL;
}

/* "sda2 (ext4, 31 GB)". Free with g_free. */
static gchar *
partition_text (const MdPartition *p)
{
  const gchar *name = strrchr (p->name, '/');
  gchar       *size = md_size_text (p->size);
  gchar       *text = g_strdup_printf ("%s (%s, %s)", name != NULL ? name + 1 : p->name,
                                       p->type != NULL ? p->type : _("unknown"), size);

  g_free (size);
  return text;
}

/* ---- the list of the disks ---------------------------------------------- */

static void
each_view (Window *w, GFunc function, gpointer data)
{
  GList *children = gtk_container_get_children (GTK_CONTAINER (w->list)), *l;

  /* the row that says that more disks are coming is not one of them */
  for (l = children; l != NULL; l = l->next)
    if (g_object_get_data (G_OBJECT (l->data), "md-view") != NULL)
      function (l->data, data);
  g_list_free (children);
}

static void
update_view (gpointer widget, gpointer data)
{
  Window       *w = data;
  const MdDisk *disk = md_disk_view_get_disk (widget);
  const MdDisk *copied = copied_disk (w);
  MdDisk       *part_on = NULL;
  const MdPartition *part = copied_partition (w, &part_on);
  gchar        *note = NULL;
  gboolean      warning = FALSE;
  gboolean      selected = g_strcmp0 (disk->name, w->selected) == 0;

  md_disk_view_set_selected (widget, selected);
  md_disk_view_set_piece (widget, selected ? w->selected_at : -1);
  md_disk_view_set_copied (widget, copied == disk);
  md_disk_view_set_copied_partition (widget, part != NULL && part_on == disk
                                                 ? part->name : NULL);
  /* With a partition copied, each disk says if it has room for it. */
  if (part != NULL)
    {
      const MdPartition *busy = mounted_on (disk);
      MdSegment          space;
      gchar             *size = md_size_text (part->size);

      if (disk->system)
        {
          note = g_strdup (_("The running system is on this disk: it cannot be written."));
          warning = TRUE;
        }
      else if (busy != NULL)
        note = g_strdup_printf (_("In use: %s is mounted on %s. Unmount it to paste here."),
                                busy->name, busy->mount);
      else if (md_disk_free_for (disk, part->size, &space))
        {
          gchar *room = md_size_text (md_free_room (disk, &space));

          note = g_strdup_printf (_("Paste here: there is free space for it (%s)."), room);
          g_free (room);
        }
      else if (md_free_room (disk, &space) > 0 && can_shrink (part))
        {
          gchar *room = md_size_text (md_free_room (disk, &space));

          note = g_strdup_printf (_("Its free space is smaller (%s): Paste measures whether the partition fits when made smaller."), room);
          g_free (room);
        }
      else
        note = g_strdup_printf (_("No free space of %s on this disk."), size);
      g_free (size);
    }
  /* With a disk copied, each of the others says what a paste would do. */
  if (copied != NULL && copied != disk)
    {
      if (disk->system)
        {
          note = g_strdup (_("The running system is on this disk: it cannot be written."));
          warning = TRUE;
        }
      else
        switch (md_fit (copied, disk->size))
          {
          case MD_FIT_YES:
            note = g_strdup_printf (_("Paste here: %s fits."), md_disk_title (copied));
            break;
          case MD_FIT_PARTITIONS:
            {
              gchar *end = md_size_text (md_disk_end (copied));

              note = g_strdup_printf (_("Paste here: this disk is smaller, but the partitions fit (they end at %s)."), end);
              g_free (end);
              break;
            }
          case MD_FIT_SHRINK:
            note = g_strdup (_("Paste here: this disk is smaller, the partitions with data would be made smaller to fit."));
            break;
          case MD_FIT_NO:
            {
              gchar *least = md_size_text (md_disk_least (copied));

              note = g_strdup_printf (_("Too small: even with its partitions made smaller, %s needs about %s."),
                                      md_disk_title (copied), least);
              g_free (least);
              warning = TRUE;
              break;
            }
          }
    }
  md_disk_view_set_note (widget, note, warning);
  g_free (note);
}

/* What can be done depends on what is chosen: the rest is greyed. */
/* Can it be unplugged? Only such a disk is switched off: one that is inside
 * the computer would be gone until the next start. */
static gboolean
can_be_unplugged (const MdDisk *disk)
{
  return !disk->system && (disk->removable || g_strcmp0 (disk->bus, "usb") == 0);
}

static void
update_actions (Window *w)
{
  MdDisk   *disk = disk_named (w, w->selected);
  MdSegment piece = { NULL, 0, 0 };
  gboolean  has_piece = chosen_piece (w, disk, &piece);
  const MdPartition *p = has_piece ? piece.partition : NULL;
  gboolean  copied = copied_disk (w) != NULL || copied_partition (w, NULL) != NULL;
  const struct { const gchar *name; gboolean enabled; } all[] = {
    { "copy", disk != NULL }, { "copy-disk", disk != NULL },
    { "paste", disk != NULL && copied },
    { "to-image", disk != NULL }, { "from-image", disk != NULL },
    { "information", disk != NULL }, { "information-disk", disk != NULL },
    { "eject", disk != NULL && can_be_unplugged (disk) },
    { "forget", copied }, { "part-to-image", p != NULL },
    { "new-partition", disk != NULL && (!has_piece || p == NULL) },
    { "edit-partition", p != NULL }, { "delete-partition", p != NULL },
    { "mount", p != NULL && p->mount == NULL && p->type != NULL },
    { "unmount", p != NULL && p->mount != NULL },
  };
  guint i;

  for (i = 0; i < G_N_ELEMENTS (all); i++)
    g_simple_action_set_enabled (
        G_SIMPLE_ACTION (g_action_map_lookup_action (G_ACTION_MAP (w->window), all[i].name)),
        all[i].enabled);
  gtk_widget_set_visible (w->forget, copied);
  gtk_widget_set_visible (w->eject, disk != NULL && can_be_unplugged (disk));
}

/* What is chosen now, written down. */
static void
remember_selection (Window *w)
{
  MdDisk   *disk = disk_named (w, w->selected);
  MdSegment piece = { NULL, 0, 0 };

  g_clear_pointer (&w->selected_serial, g_free);
  g_clear_pointer (&w->selected_part, g_free);
  w->selected_size = w->selected_piece_size = 0;
  if (disk == NULL)
    return;
  w->selected_serial = g_strdup (disk->serial);
  w->selected_size = disk->size;
  if (chosen_piece (w, disk, &piece))
    {
      w->selected_piece_size = piece.size;
      w->selected_part = piece.partition != NULL ? g_strdup (piece.partition->name) : NULL;
    }
}

/* Is what was chosen still the same thing, on the disks as they are now? */
static gboolean
selection_stands (Window *w, gboolean *piece_stands)
{
  MdDisk   *disk = disk_named (w, w->selected);
  MdSegment piece = { NULL, 0, 0 };

  *piece_stands = FALSE;
  if (disk == NULL || disk->size != w->selected_size ||
      g_strcmp0 (disk->serial, w->selected_serial) != 0)
    return FALSE;
  *piece_stands = chosen_piece (w, disk, &piece) && piece.size == w->selected_piece_size &&
                  g_strcmp0 (piece.partition != NULL ? piece.partition->name : NULL,
                             w->selected_part) == 0;
  return TRUE;
}

static void
update_views (Window *w)
{
  const MdDisk *copied = copied_disk (w);
  const MdDisk *selected = disk_named (w, w->selected);
  const MdPartition *part = copied_partition (w, NULL);
  MdSegment     piece;
  gchar        *text;

  each_view (w, update_view, w);
  remember_selection (w);
  update_actions (w);
  if (part != NULL)
    {
      gchar *what = partition_text (part);

      if (selected != NULL && chosen_piece (w, selected, &piece) && piece.partition == NULL)
        text = g_strdup_printf (_("%s is copied. Paste to put it in this free space of %s."),
                                what, selected->name);
      else
        text = g_strdup_printf (_("%s is copied. Click on the free space of a disk, then Paste."),
                                what);
      g_free (what);
    }
  else if (selected != NULL && copied == NULL && chosen_piece (w, selected, &piece))
    {
      if (piece.partition != NULL)
        {
          gchar *what = partition_text (piece.partition);

          text = g_strdup_printf (_("%s is chosen. Copy it, then paste it in the free space of a disk."), what);
          g_free (what);
        }
      else
        text = g_strdup (_("Free space is chosen. A partition that was copied can be pasted here."));
    }
  else if (copied != NULL && selected != NULL && selected != copied)
    text = g_strdup_printf (_("%s is copied. Paste to write it on %s."),
                            md_disk_title (copied), selected->name);
  else if (copied != NULL)
    text = g_strdup_printf (_("%s is copied. Choose the disk to write it on, then Paste."),
                            md_disk_title (copied));
  else if (selected != NULL)
    text = g_strdup_printf (_("%s is chosen. Copy it, or make an image of it."),
                            selected->name);
  else
    text = g_strdup (_("Choose a disk."));
  set_status (w, text);
  g_free (text);
}

static void paste (Window *w);

/* The menu of the right button belongs to a view, and has the mouse for itself
 * while it is open. The view is made again when the disks are read: the menu
 * is closed before, or no click would reach the window any more. */
static void
close_view_menu (Window *w)
{
  GtkWidget *menu = w->menu;

  if (menu == NULL)
    return;
  gtk_menu_popdown (GTK_MENU (menu));
  gtk_widget_destroy (menu);
}

/* "Information": everything that is known of a disk, or of one of its
 * partitions, in a window of its own. The text of the view, a line a thing,
 * laid out: a picture, the facts in two columns, the words at the bottom. */
static void
show_information (Window *w, const MdDisk *disk, const MdPartition *p)
{
  gchar      *text = p != NULL ? md_disk_view_about_partition (disk, p) : md_disk_view_about_disk (disk);
  gchar     **lines = g_strsplit (text, "\n", -1);
  gchar     **head = g_strsplit (lines[0], "  —  ", 2);
  GtkWidget  *dialog = gtk_dialog_new_with_buttons (p != NULL ? _("Information on the partition")
                                                              : _("Information on the disk"),
                                                    GTK_WINDOW (w->window),
                                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT |
                                                    GTK_DIALOG_USE_HEADER_BAR, NULL, NULL);
  GtkWidget  *box = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  GtkWidget  *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 14);
  GtkWidget  *names = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget  *icon, *title, *under, *grid = gtk_grid_new (), *picture, *frame;
  gchar      *markup;
  gint        row = 0;
  guint       i;

  gtk_widget_set_name (dialog, "md-information");
  gtk_container_set_border_width (GTK_CONTAINER (box), 18);
  gtk_box_set_spacing (GTK_BOX (box), 14);

  icon = gtk_image_new_from_icon_name (p != NULL ? "drive-harddisk-symbolic"
                                       : can_be_unplugged (disk) ? "drive-removable-media"
                                       : disk->rotates ? "drive-harddisk" : "drive-harddisk-solidstate",
                                       GTK_ICON_SIZE_DIALOG);
  gtk_image_set_pixel_size (GTK_IMAGE (icon), 48);
  title = gtk_label_new (NULL);
  markup = g_markup_printf_escaped ("<span size=\"x-large\" weight=\"bold\">%s</span>", head[0]);
  gtk_label_set_markup (GTK_LABEL (title), markup);
  g_free (markup);
  gtk_label_set_xalign (GTK_LABEL (title), 0);
  under = gtk_label_new (head[1] != NULL ? head[1] : "");
  gtk_label_set_xalign (GTK_LABEL (under), 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (under), "dim-label");
  gtk_box_pack_start (GTK_BOX (names), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (names), under, FALSE, FALSE, 0);
  gtk_widget_set_valign (names, GTK_ALIGN_CENTER);
  gtk_box_pack_start (GTK_BOX (top), icon, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (top), names, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (box), top, FALSE, FALSE, 0);

  /* the picture: the disk as it is drawn in the list, a partition as a bar
   * filled for what is in use */
  picture = p != NULL ? md_partition_bar_new (p) : md_disk_view_new (disk);
  if (p == NULL)
    gtk_widget_set_has_tooltip (picture, FALSE);
  gtk_box_pack_start (GTK_BOX (box), picture, FALSE, FALSE, 0);
  if (p != NULL)
    {
      /* under the bar, what it shows */
      GtkWidget *caption;
      gchar     *words;

      if (p->used >= 0 && p->size > 0)
        {
          gchar *used = md_size_text ((guint64) p->used);
          gchar *left = md_size_text (p->size > (guint64) p->used ? p->size - (guint64) p->used : 0);

          words = g_strdup_printf (_("%s in use  ·  %s free"), used, left);
          g_free (used);
          g_free (left);
        }
      else if (md_partition_role (p, NULL) != NULL && p->type == NULL)
        words = NULL;   /* the words at the bottom say what it is */
      else
        words = g_strdup (_("How much of it is in use is not known."));
      caption = gtk_label_new (words != NULL ? words : "");
      g_free (words);
      gtk_label_set_xalign (GTK_LABEL (caption), 0);
      gtk_style_context_add_class (gtk_widget_get_style_context (caption), "dim-label");
      gtk_widget_set_margin_top (caption, -8);
      if (*gtk_label_get_text (GTK_LABEL (caption)) != '\0')
        gtk_box_pack_start (GTK_BOX (box), caption, FALSE, FALSE, 0);
      else
        gtk_widget_destroy (caption);
    }

  gtk_grid_set_column_spacing (GTK_GRID (grid), 16);
  gtk_grid_set_row_spacing (GTK_GRID (grid), 7);
  for (i = 1; lines[i] != NULL && *lines[i] != '\0'; i++)
    {
      gchar     *colon = strstr (lines[i], ": ");
      GtkWidget *name, *value;

      if (colon == NULL)
        continue;
      *colon = '\0';
      name = gtk_label_new (lines[i]);
      gtk_label_set_xalign (GTK_LABEL (name), 1);
      gtk_widget_set_valign (name, GTK_ALIGN_START);
      gtk_style_context_add_class (gtk_widget_get_style_context (name), "dim-label");
      value = gtk_label_new (colon + 2);
      gtk_label_set_xalign (GTK_LABEL (value), 0);
      gtk_label_set_selectable (GTK_LABEL (value), TRUE);
      gtk_widget_set_can_focus (value, FALSE);   /* no cursor in the first one */
      gtk_label_set_line_wrap (GTK_LABEL (value), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (value), 52);
      gtk_grid_attach (GTK_GRID (grid), name, 0, row, 1, 1);
      gtk_grid_attach (GTK_GRID (grid), value, 1, row++, 1, 1);
    }
  frame = gtk_frame_new (NULL);
  gtk_container_set_border_width (GTK_CONTAINER (grid), 14);
  gtk_container_add (GTK_CONTAINER (frame), grid);
  gtk_box_pack_start (GTK_BOX (box), frame, FALSE, FALSE, 0);

  /* the words: what such a partition is for, what is never done to this disk */
  for (; lines[i] != NULL; i++)
    if (*lines[i] != '\0')
      {
        GtkWidget *words = gtk_label_new (lines[i]);

        gtk_label_set_xalign (GTK_LABEL (words), 0);
        gtk_label_set_line_wrap (GTK_LABEL (words), TRUE);
        gtk_label_set_max_width_chars (GTK_LABEL (words), 70);
        gtk_box_pack_start (GTK_BOX (box), words, FALSE, FALSE, 0);
      }

  g_strfreev (head);
  g_strfreev (lines);
  g_free (text);
  g_signal_connect (dialog, "response", G_CALLBACK (gtk_widget_destroy), NULL);
  if (w->information != NULL)
    gtk_widget_destroy (w->information);
  w->information = dialog;
  g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &w->information);
  gtk_widget_show_all (dialog);
  gtk_window_present (GTK_WINDOW (dialog));
}

/* Information on what is chosen: its piece if it is a partition, else the disk. */
static void
on_information (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window      *w = state_of (data);
  const MdDisk *disk = disk_named (w, w->selected);
  MdSegment    piece = { NULL, 0, 0 };

  if (disk == NULL)
    return;
  /* "information-disk" is about the disk, whatever piece is chosen */
  if (strcmp (g_action_get_name (G_ACTION (action)), "information") == 0 &&
      chosen_piece (w, disk, &piece) && piece.partition != NULL)
    show_information (w, disk, piece.partition);
  else
    show_information (w, disk, NULL);
}

static gboolean
view_pressed (GtkWidget *view, GdkEventButton *event, gpointer data)
{
  Window          *w = data;
  const MdSegment *piece = md_disk_view_segment_at (view, event->x, event->y);

  g_free (w->selected);
  w->selected = g_strdup (md_disk_view_get_disk (view)->name);
  w->selected_at = piece != NULL ? (gint64) piece->start : -1;
  update_views (w);
  if (event->type == GDK_2BUTTON_PRESS && event->button == GDK_BUTTON_PRIMARY)
    {
      show_information (w, md_disk_view_get_disk (view), piece != NULL ? piece->partition : NULL);
      return TRUE;
    }
  if (event->button == GDK_BUTTON_SECONDARY)
    {
      GMenu     *model = g_menu_new ();
      GtkWidget *menu;

      const MdDisk *disk = md_disk_view_get_disk (view);
      GMenu        *part = g_menu_new (), *whole = g_menu_new ();

      /* what was clicked first, then the disk it is on */
      if (piece != NULL && piece->partition != NULL)
        {
          g_menu_append (part, _("Copy this partition"), "win.copy");
          g_menu_append (part, _("Make an image of this partition…"), "win.part-to-image");
          g_menu_append (part, piece->partition->mount != NULL
                                   ? _("Unmount") : _("Mount"),
                         piece->partition->mount != NULL ? "win.unmount" : "win.mount");
          g_menu_append (part, _("Change label and name…"), "win.edit-partition");
          g_menu_append (part, _("Delete this partition…"), "win.delete-partition");
          g_menu_append (part, _("Information on this partition"), "win.information");
        }
      else if (piece != NULL)
        {
          g_menu_append (part, _("Paste here…"), "win.paste");
          g_menu_append (part, _("New partition here…"), "win.new-partition");
        }
      g_menu_append (whole, _("Copy this disk"), "win.copy-disk");
      if (piece == NULL || piece->partition != NULL)
        g_menu_append (whole, _("Paste on this disk…"), "win.paste");
      g_menu_append (whole, _("Make an image of this disk…"), "win.to-image");
      g_menu_append (whole, _("Write an image on this disk…"), "win.from-image");
      if (can_be_unplugged (disk))
        g_menu_append (whole, _("Unmount and disconnect this disk"), "win.eject");
      g_menu_append (whole, _("Information on this disk"), "win.information-disk");
      if (copied_disk (w) != NULL || copied_partition (w, NULL) != NULL)
        g_menu_append (model, _("Cancel the copy"), "win.forget");
      g_menu_append_section (model, NULL, G_MENU_MODEL (part));
      g_menu_append_section (model, NULL, G_MENU_MODEL (whole));
      g_object_unref (part);
      g_object_unref (whole);
      menu = gtk_menu_new_from_model (G_MENU_MODEL (model));
      gtk_menu_attach_to_widget (GTK_MENU (menu), view, NULL);
      close_view_menu (w);
      w->menu = menu;
      g_object_add_weak_pointer (G_OBJECT (menu), (gpointer *) &w->menu);
      gtk_menu_popup_at_pointer (GTK_MENU (menu), (GdkEvent *) event);
      g_object_unref (model);
    }
  /* the press goes on to who waits for it: with it a drag begins */
  return event->button == GDK_BUTTON_SECONDARY;
}

/* A disk dragged on another: copied, then pasted there. */
static void
drag_get (GtkWidget *view, GdkDragContext *context, GtkSelectionData *data,
          guint info, guint time, gpointer user_data)
{
  Window       *w = user_data;
  const MdDisk *disk = md_disk_view_get_disk (view);
  MdSegment     piece;
  gchar        *name;

  /* the press that began the drag chose the piece: a partition goes alone */
  if (chosen_piece (w, disk, &piece) && piece.partition != NULL)
    name = g_strdup_printf ("%s\n%s", disk->name, piece.partition->name);
  else
    name = g_strdup (disk->name);
  gtk_selection_data_set (data, gtk_selection_data_get_target (data), 8,
                          (const guchar *) name, (gint) strlen (name));
  g_free (name);
}

static void copy_disk (Window *w, const MdDisk *disk);
static void copy_partition (Window *w, const MdDisk *disk, const MdPartition *p);

static void
drag_received (GtkWidget *view, GdkDragContext *context, gint x, gint y,
               GtkSelectionData *data, guint info, guint time,
               gpointer user_data)
{
  Window      *w = user_data;
  const guchar *bytes = gtk_selection_data_get_data (data);
  gint          length = gtk_selection_data_get_length (data);
  gchar        *name = length > 0 ? g_strndup ((const gchar *) bytes, length) : NULL;
  gchar        *part = name != NULL ? strchr (name, '\n') : NULL;
  MdDisk       *source;
  const MdSegment *piece = md_disk_view_segment_at (view, x, y);

  if (part != NULL)
    *part++ = '\0';
  source = disk_named (w, name);
  gtk_drag_finish (context, source != NULL, FALSE, time);
  if (md_window_is_busy (w->window))
    source = NULL;
  if (source != NULL && part != NULL)
    {
      /* a partition, dropped on free space: on its own disk too */
      const MdPartition *p = NULL;
      guint              i;

      for (i = 0; i < source->partitions->len; i++)
        if (strcmp (((MdPartition *) g_ptr_array_index (source->partitions, i))->name, part) == 0)
          p = g_ptr_array_index (source->partitions, i);
      if (p != NULL && piece != NULL && piece->partition == NULL)
        {
          copy_partition (w, source, p);
          g_free (w->selected);
          w->selected = g_strdup (md_disk_view_get_disk (view)->name);
          w->selected_at = (gint64) piece->start;
          update_views (w);
          paste (w);
        }
    }
  else if (source != NULL && source != md_disk_view_get_disk (view))
    {
      copy_disk (w, source);
      g_free (w->selected);
      w->selected = g_strdup (md_disk_view_get_disk (view)->name);
      w->selected_at = -1;
      update_views (w);
      paste (w);
    }
  g_free (name);
}

static void
destroy_child (GtkWidget *widget, gpointer data)
{
  gtk_widget_destroy (widget);
}

/* The label is made again with the list: only the one that is there now
 * takes the pointer away with it. */
static void
more_label_gone (GtkWidget *label, gpointer data)
{
  Window *w = data;

  if (w->more_label == label)
    w->more_label = NULL;
}

static void
show_disks (Window *w)
{
  static const GtkTargetEntry target = { "application/x-manzolo-disk",
                                         GTK_TARGET_SAME_APP, 0 };
  guint64 largest = 0;
  guint   i;

  /* "Information" draws a disk of those that are going away */
  if (w->information != NULL)
    gtk_widget_destroy (w->information);
  gtk_container_foreach (GTK_CONTAINER (w->list),
                         destroy_child, NULL);
  for (i = 0; w->disks != NULL && i < w->disks->len; i++)
    largest = MAX (largest, ((MdDisk *) g_ptr_array_index (w->disks, i))->size);
  for (i = 0; w->disks != NULL && i < w->disks->len; i++)
    {
      GtkWidget *view = md_disk_view_new (g_ptr_array_index (w->disks, i));

      g_signal_connect (view, "button-press-event", G_CALLBACK (view_pressed), w);
      gtk_drag_source_set (view, GDK_BUTTON1_MASK, &target, 1, GDK_ACTION_COPY);
      gtk_drag_dest_set (view, GTK_DEST_DEFAULT_ALL, &target, 1, GDK_ACTION_COPY);
      g_signal_connect (view, "drag-data-get", G_CALLBACK (drag_get), w);
      g_signal_connect (view, "drag-data-received", G_CALLBACK (drag_received), w);
      gtk_box_pack_start (GTK_BOX (w->list), view, FALSE, FALSE, 0);
      if (largest > 0 && w->disks->len > 1)
        md_disk_view_set_scale (view, (gdouble) ((MdDisk *) g_ptr_array_index (w->disks, i))->size / (gdouble) largest);
    }
  if (w->coming != NULL)
    {
      /* more are coming */
      GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
      GtkWidget *spinner = gtk_spinner_new ();

      gtk_spinner_start (GTK_SPINNER (spinner));
      w->more_label = gtk_label_new (gtk_label_get_text (GTK_LABEL (w->reading_label)));
      g_signal_connect (w->more_label, "destroy", G_CALLBACK (more_label_gone), w);
      gtk_widget_set_halign (row, GTK_ALIGN_CENTER);
      gtk_widget_set_margin_top (row, 14);
      gtk_box_pack_start (GTK_BOX (row), spinner, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (row), w->more_label, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (w->list), row, FALSE, FALSE, 0);
    }
  gtk_widget_show_all (w->list);
  {
    gboolean piece_stands;

    /* another disk under the same name, another partition at the same
     * place: what was chosen is no longer there */
    if (!selection_stands (w, &piece_stands))
      g_clear_pointer (&w->selected, g_free);
    if (w->selected == NULL || !piece_stands)
      w->selected_at = -1;
  }
  if (copied_disk (w) == NULL && copied_partition (w, NULL) == NULL)
    forget_copied (w);
  update_views (w);
}

/* ---- reading the disks -------------------------------------------------- */

static void
listed (gint status, gpointer data)
{
  Window *w = data;
  MdRun  *run = w->listing;

  if (w->coming != NULL)
    g_string_free (w->coming, TRUE);
  w->coming = NULL;

  w->listing = NULL;
  /* whatever the reading says, the views are made again */
  close_view_menu (w);
  if (status == 0)
    {
      GPtrArray *disks = md_disks_parse (md_run_output (run));
      guint      i;

      for (i = 0; i < disks->len; i++)
        {
          MdDisk *disk = g_ptr_array_index (disks, i);

          disk->sequence = md_disk_sequence (disk->name);
        }
      /* The views read the old disks: they go before those do. */
      gtk_container_foreach (GTK_CONTAINER (w->list),
                             destroy_child, NULL);
      g_clear_pointer (&w->disks, g_ptr_array_unref);
      w->disks = disks;
      show_disks (w);
      if (w->after != NULL)
        set_status (w, w->after);
      g_clear_pointer (&w->after, g_free);
      if (disks->len > 0)
        gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "disks");
      else
        {
          gtk_label_set_text (GTK_LABEL (w->nothing_label), _("No disk was found."));
          gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "nothing");
        }
    }
  else
    {
      /* nothing is known of the disks now: nothing is done on what was */
      gtk_container_foreach (GTK_CONTAINER (w->list), destroy_child, NULL);
      g_clear_pointer (&w->disks, g_ptr_array_unref);
      g_clear_pointer (&w->selected, g_free);
      w->selected_at = -1;
      g_clear_pointer (&w->after, g_free);
      show_disks (w);
      gtk_label_set_text (GTK_LABEL (w->nothing_label),
                          _("The disks could not be read.\n\nIt takes the rights of the administrator, and the manzolo-disk-clone of this same version."));
      gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "nothing");
      set_status (w, _("The disks could not be read."));
    }
  md_run_free (run);
}

/* A line of the list as it comes: the tool says which disk and which
 * partition it is looking at, and so does who waits. */
static void
listing_line (const gchar *line, gpointer data)
{
  Window *w = data;
  gchar  *text = md_reading_text (line);

  /* the first time there is nothing to look at meanwhile: each disk is shown
   * as soon as the tool has told all of it, which is when the next begins */
  if (w->coming != NULL)
    {
      /* "reading DISK disk" comes before anything is asked of a disk; a tool
       * of before says only "disk", when it has asked */
      if ((g_str_has_prefix (line, "disk\t") ||
           (g_str_has_prefix (line, "reading\t") && g_str_has_suffix (line, "\tdisk"))) &&
          w->coming->len > 0 && w->coming->len != w->shown)
        {
          w->shown = w->coming->len;
          gtk_container_foreach (GTK_CONTAINER (w->list), destroy_child, NULL);
          g_clear_pointer (&w->disks, g_ptr_array_unref);
          w->disks = md_disks_parse (w->coming->str);
          show_disks (w);
          gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "disks");
        }
      g_string_append (w->coming, line);
      g_string_append_c (w->coming, '\n');
    }
  if (text == NULL)
    return;
  gtk_label_set_text (GTK_LABEL (w->reading_label), text);
  if (w->more_label != NULL)
    gtk_label_set_text (GTK_LABEL (w->more_label), text);
  set_status (w, text);
  g_free (text);
}

const gchar *
md_window_reading (GtkWidget *window)
{
  return gtk_label_get_text (GTK_LABEL (state_of (window)->reading_label));
}

void
md_window_refresh (GtkWidget *window)
{
  static const MdRunCallbacks callbacks = { listing_line, NULL, NULL, listed };
  Window *w = state_of (window);
  gchar  *arguments[] = { "--list", NULL };
  GError *error = NULL;

  if (w->listing != NULL || w->flow != NULL || w->chore != NULL || w->planning != NULL)
    return;
  if (w->coming != NULL)
    g_string_free (w->coming, TRUE);
  w->coming = NULL;
  if (w->disks == NULL)
    {
      gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "reading");
      w->coming = g_string_new (NULL);
      w->shown = 0;
    }
  set_status (w, _("Reading the disks…"));
  gtk_label_set_text (GTK_LABEL (w->reading_label), _("Reading the disks…"));
  w->listing = md_run_start (arguments, &callbacks, w, &error);
  if (w->listing == NULL)
    {
      gtk_label_set_text (GTK_LABEL (w->nothing_label),
                          _("manzolo-disk-clone is not installed: it is the tool that does the work.\n\nIts package is manzolo-disk-clone."));
      gtk_stack_set_visible_child_name (GTK_STACK (w->stack), "nothing");
      set_status (w, error->message);
      g_clear_error (&error);
    }
}

gboolean
md_window_is_busy (GtkWidget *window)
{
  Window *w = state_of (window);

  return w->listing != NULL || w->flow != NULL || w->chore != NULL || w->planning != NULL ||
         w->rebuild != 0;
}

gboolean
md_window_select (GtkWidget *window, const gchar *disk)
{
  Window *w = state_of (window);

  if (disk_named (w, disk) == NULL)
    return FALSE;
  g_free (w->selected);
  w->selected = g_strdup (disk);
  w->selected_at = -1;
  update_views (w);
  return TRUE;
}

gboolean
md_window_select_piece (GtkWidget *window, const gchar *disk, const gchar *piece)
{
  Window  *w = state_of (window);
  MdDisk  *d = disk_named (w, disk);
  GArray  *segments;
  gint64   at = -1;
  guint    i, free_wanted = 0, free_seen = 0;

  if (d == NULL || piece == NULL)
    return FALSE;
  if (g_str_has_prefix (piece, "free"))
    free_wanted = piece[4] != '\0' ? (guint) g_ascii_strtoull (piece + 4, NULL, 10) : 1;
  segments = md_disk_segments (d);
  for (i = 0; i < segments->len && at < 0; i++)
    {
      const MdSegment *s = &g_array_index (segments, MdSegment, i);

      if (s->partition != NULL ? strcmp (s->partition->name, piece) == 0
                               : (free_wanted != 0 && ++free_seen == free_wanted))
        at = (gint64) s->start;
    }
  g_array_unref (segments);
  if (at < 0)
    return FALSE;
  g_free (w->selected);
  w->selected = g_strdup (disk);
  w->selected_at = at;
  update_views (w);
  return TRUE;
}

const gchar *
md_window_selected (GtkWidget *window)
{
  return state_of (window)->selected;
}

/* ---- one thing asked to the tool ---------------------------------------- */

static void
flow_end (Flow *flow)
{
  Window *w = flow->w;

  if (flow->pulse != 0)
    g_source_remove (flow->pulse);
  if (flow->show != 0)
    g_source_remove (flow->show);
  if (flow->again != 0)
    g_source_remove (flow->again);
  if (flow->dialog != NULL)
    gtk_widget_destroy (flow->dialog);
  md_run_free (flow->run);
  md_job_free (flow->job);
  g_free (flow->message_title);
  g_free (flow->message_text);
  g_free (flow->token);
  g_free (flow->question_title);
  g_free (flow->question_text);
  g_free (flow);
  w->flow = NULL;
  md_window_refresh (w->window);
}

static void
flow_line (const gchar *line, gpointer data)
{
  Flow          *flow = data;
  GtkTextBuffer *buffer;
  GtkTextIter    end;

  /* The lines of the progress would fill the log with numbers. */
  if (md_progress_of (line) >= 0)
    return;
  gtk_label_set_text (GTK_LABEL (flow->line), line);
  buffer = gtk_text_view_get_buffer (GTK_TEXT_VIEW (flow->log));
  gtk_text_buffer_get_end_iter (buffer, &end);
  gtk_text_buffer_insert (buffer, &end, line, -1);
  gtk_text_buffer_insert (buffer, &end, "\n", 1);
  gtk_text_view_scroll_to_mark (GTK_TEXT_VIEW (flow->log),
                                gtk_text_buffer_get_insert (buffer), 0, FALSE, 0, 0);
}

static void
flow_progress (gdouble fraction, gpointer data)
{
  Flow  *flow = data;
  gchar *text = g_strdup_printf ("%d%%", (gint) (fraction * 100));

  flow->measured = TRUE;
  gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (flow->bar), fraction);
  gtk_progress_bar_set_text (GTK_PROGRESS_BAR (flow->bar), text);
  g_free (text);
}

static void
flow_event (const MdEvent *event, gpointer data)
{
  Flow *flow = data;

  if (event->kind == MD_EVENT_CONFIRM)
    {
      g_free (flow->token);
      g_free (flow->question_title);
      g_free (flow->question_text);
      flow->token = g_strdup (event->token);
      flow->question_title = g_strdup (event->title);
      flow->question_text = g_strdup (event->text);
    }
  /* The box that follows every failure says less than the one before it. */
  else if (event->kind == MD_EVENT_MESSAGE &&
           strcmp (event->title, "Operation not completed") != 0)
    {
      g_free (flow->message_title);
      g_free (flow->message_text);
      flow->message_title = g_strdup (event->title);
      flow->message_text = g_strdup (event->text);
    }
}

/* Does the job write on a disk? Its question is then the last stop. */
static gboolean
writes_on_a_disk (const MdJob *job)
{
  return job->operation == MD_DISK_TO_DISK || job->operation == MD_IMAGE_TO_DISK ||
         job->operation == MD_PARTITION || job->operation == MD_NEW_PARTITION ||
         job->operation == MD_DELETE_PARTITION;
}

static void
flow_done (gint status, gpointer data)
{
  Flow   *flow = data;
  Window *w = flow->w;

  if (flow->show != 0)
    {
      g_source_remove (flow->show);
      flow->show = 0;
    }
  if (flow->dialog != NULL)
    gtk_widget_hide (flow->dialog);

  if (status == 3 && flow->token != NULL)
    {
      GtkWidget *dialog, *button;
      gint       answer;

      dialog = gtk_message_dialog_new (GTK_WINDOW (w->window), GTK_DIALOG_MODAL,
                                       writes_on_a_disk (flow->job)
                                           ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION,
                                       GTK_BUTTONS_NONE, "%s", flow->question_title);
      gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog), "%s",
                                                flow->question_text);
      gtk_widget_set_name (dialog, "md-question");
      gtk_widget_set_size_request (dialog, 520, -1);
      gtk_dialog_add_button (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL);
      if (writes_on_a_disk (flow->job))
        {
          gchar *label = flow->job->operation == MD_DELETE_PARTITION
              ? g_strdup_printf (_("_Delete %s"), flow->job->source)
              : g_strdup_printf (_("_Write on %s"), flow->job->target);

          button = gtk_dialog_add_button (GTK_DIALOG (dialog), label, GTK_RESPONSE_YES);
          gtk_style_context_add_class (gtk_widget_get_style_context (button),
                                       "destructive-action");
          g_free (label);
        }
      else
        gtk_dialog_add_button (GTK_DIALOG (dialog), _("_Start"), GTK_RESPONSE_YES);
      /* A key pressed too soon answers no. */
      gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
      answer = gtk_dialog_run (GTK_DIALOG (dialog));
      gtk_widget_destroy (dialog);
      if (answer == GTK_RESPONSE_YES)
        {
          md_job_approve (flow->job, flow->token);
          g_clear_pointer (&flow->token, g_free);
          md_run_free (flow->run);
          flow->run = NULL;
          flow_run (flow);
          return;
        }
      set_status (w, _("Nothing was written."));
    }
  else if (status == 0)
    say (w, GTK_MESSAGE_INFO, _("Done"),
         flow->message_text != NULL ? flow->message_text : NULL);
  else
    say (w, GTK_MESSAGE_ERROR,
         flow->message_title != NULL ? flow->message_title : _("It did not go to the end"),
         flow->message_text != NULL
             ? flow->message_text
             : _("The tool stopped before the end, and said nothing more. Its log is in /var/log/clone_script.log."));
  flow_end (flow);
}

static gboolean
flow_pulse (gpointer data)
{
  Flow *flow = data;

  if (!flow->measured)
    gtk_progress_bar_pulse (GTK_PROGRESS_BAR (flow->bar));
  return G_SOURCE_CONTINUE;
}

static gboolean
flow_stop_again (gpointer data)
{
  Flow *flow = data;

  flow->again = 0;
  if (flow->stop != NULL)
    gtk_widget_set_sensitive (flow->stop, TRUE);
  return G_SOURCE_REMOVE;
}

static void
flow_stop (GtkButton *button, gpointer data)
{
  Flow *flow = data;

  gtk_widget_set_sensitive (flow->stop, FALSE);
  gtk_label_set_text (GTK_LABEL (flow->line), _("Stopping…"));
  md_run_stop (flow->run);
  /* the request can be lost (a password not given): it can be made again */
  if (flow->again == 0)
    flow->again = g_timeout_add_seconds (8, flow_stop_again, flow);
}

/* The window of the progress: shown only for a work that lasts. */
static gboolean
flow_show (gpointer data)
{
  Flow *flow = data;

  flow->show = 0;
  gtk_widget_show_all (flow->dialog);
  return G_SOURCE_REMOVE;
}

static gboolean
keep_open (GtkWidget *widget, GdkEvent *event, gpointer data)
{
  return TRUE;
}

static void
flow_window (Flow *flow)
{
  GtkWidget *box, *scrolled, *expander, *buttons;

  flow->dialog = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_widget_set_name (flow->dialog, "md-progress");
  gtk_window_set_title (GTK_WINDOW (flow->dialog), _("At work"));
  gtk_window_set_transient_for (GTK_WINDOW (flow->dialog), GTK_WINDOW (flow->w->window));
  gtk_window_set_modal (GTK_WINDOW (flow->dialog), TRUE);
  gtk_window_set_default_size (GTK_WINDOW (flow->dialog), 620, -1);
  g_signal_connect (flow->dialog, "delete-event", G_CALLBACK (keep_open), NULL);

  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_container_set_border_width (GTK_CONTAINER (box), 16);
  gtk_container_add (GTK_CONTAINER (flow->dialog), box);

  flow->bar = gtk_progress_bar_new ();
  gtk_progress_bar_set_show_text (GTK_PROGRESS_BAR (flow->bar), TRUE);
  gtk_progress_bar_set_text (GTK_PROGRESS_BAR (flow->bar), " ");
  gtk_box_pack_start (GTK_BOX (box), flow->bar, FALSE, FALSE, 0);

  flow->line = gtk_label_new (_("Asking the tool…"));
  gtk_label_set_xalign (GTK_LABEL (flow->line), 0);
  gtk_label_set_ellipsize (GTK_LABEL (flow->line), PANGO_ELLIPSIZE_END);
  gtk_box_pack_start (GTK_BOX (box), flow->line, FALSE, FALSE, 0);

  expander = gtk_expander_new (_("Everything the tool says"));
  scrolled = gtk_scrolled_window_new (NULL, NULL);
  gtk_widget_set_size_request (scrolled, -1, 220);
  flow->log = gtk_text_view_new ();
  gtk_text_view_set_editable (GTK_TEXT_VIEW (flow->log), FALSE);
  gtk_text_view_set_monospace (GTK_TEXT_VIEW (flow->log), TRUE);
  gtk_container_add (GTK_CONTAINER (scrolled), flow->log);
  gtk_container_add (GTK_CONTAINER (expander), scrolled);
  gtk_box_pack_start (GTK_BOX (box), expander, TRUE, TRUE, 0);

  buttons = gtk_button_box_new (GTK_ORIENTATION_HORIZONTAL);
  gtk_button_box_set_layout (GTK_BUTTON_BOX (buttons), GTK_BUTTONBOX_END);
  flow->stop = gtk_button_new_with_mnemonic (_("_Stop"));
  g_signal_connect (flow->stop, "clicked", G_CALLBACK (flow_stop), flow);
  gtk_container_add (GTK_CONTAINER (buttons), flow->stop);
  gtk_box_pack_start (GTK_BOX (box), buttons, FALSE, FALSE, 0);
}

/* The disk that `name` (a disk, or a partition of it) was on when the disks
 * were read is not there any more, though another may have its name. */
static gboolean
was_replaced (Window *w, const gchar *name)
{
  guint i, n;

  for (i = 0; name != NULL && w->disks != NULL && i < w->disks->len; i++)
    {
      const MdDisk *disk = g_ptr_array_index (w->disks, i);
      gboolean      it = strcmp (disk->name, name) == 0;

      for (n = 0; !it && n < disk->partitions->len; n++)
        it = strcmp (((MdPartition *) g_ptr_array_index (disk->partitions, n))->name, name) == 0;
      if (it)
        {
          gchar    *now = md_disk_sequence (disk->name);
          gboolean  other = g_strcmp0 (now, disk->sequence) != 0;

          g_free (now);
          return other;
        }
    }
  return FALSE;
}

static void
say_replaced (Window *w)
{
  say (w, GTK_MESSAGE_ERROR, _("The disks have changed"),
       _("A disk was taken away or replaced after it was chosen, and another could have its name now. Nothing was written: look at the disks again, and choose anew."));
}

static void
flow_run (Flow *flow)
{
  static const MdRunCallbacks callbacks = { flow_line, flow_progress,
                                            flow_event, flow_done };
  gchar **arguments;
  GError *error = NULL;

  /* a box can stay open as long as one likes, and the tool is told a name */
  if (was_replaced (flow->w, flow->job->source) || was_replaced (flow->w, flow->job->target))
    {
      say_replaced (flow->w);
      flow_end (flow);
      return;
    }
  arguments = md_job_arguments (flow->job);
  flow->measured = FALSE;
  if (flow->dialog == NULL)
    {
      flow_window (flow);
      flow->pulse = g_timeout_add (120, flow_pulse, flow);
    }
  gtk_widget_set_sensitive (flow->stop, TRUE);
  gtk_progress_bar_set_text (GTK_PROGRESS_BAR (flow->bar), " ");
  set_status (flow->w, _("The tool is at work…"));
  flow->run = md_run_start (arguments, &callbacks, flow, &error);
  g_strfreev (arguments);
  if (flow->run == NULL)
    {
      say (flow->w, GTK_MESSAGE_ERROR, _("The tool could not be started"),
           error->message);
      g_clear_error (&error);
      flow_end (flow);
      return;
    }
  /* The checks before a question take a moment: no window for that. */
  flow->show = g_timeout_add (700, flow_show, flow);
}

void
md_window_start (GtkWidget *window, MdJob *job)
{
  Window *w = state_of (window);
  Flow   *flow;

  if (md_window_is_busy (window))
    {
      md_job_free (job);
      return;
    }
  flow = g_new0 (Flow, 1);
  flow->w = w;
  flow->job = job;
  w->flow = flow;
  flow_run (flow);
}

/* ---- copy and paste ----------------------------------------------------- */

static void
copy_disk (Window *w, const MdDisk *disk)
{
  g_free (w->copied);
  g_free (w->copied_serial);
  g_clear_pointer (&w->copied_part, g_free);
  w->copied = g_strdup (disk->name);
  w->copied_serial = g_strdup (disk->serial);
  update_views (w);
}

static void
copy_partition (Window *w, const MdDisk *disk, const MdPartition *p)
{
  copy_disk (w, disk);
  w->copied_part = g_strdup (p->name);
  w->copied_part_start = p->start;
  w->copied_part_size = p->size;
  update_views (w);
}

static MdDisk *
chosen_disk (Window *w, const gchar *otherwise)
{
  MdDisk *disk = disk_named (w, w->selected);

  if (disk == NULL)
    say (w, GTK_MESSAGE_INFO, _("No disk is chosen"), otherwise);
  return disk;
}

static void
on_copy (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window   *w = state_of (data);
  MdDisk   *disk = chosen_disk (w, _("Click on a disk first, then copy it."));
  MdSegment piece;

  if (disk == NULL)
    return;
  if (!chosen_piece (w, disk, &piece))
    copy_disk (w, disk);
  else if (piece.partition != NULL)
    copy_partition (w, disk, piece.partition);
  else
    say (w, GTK_MESSAGE_INFO, _("Free space has nothing to copy"),
         _("Click on a partition to copy it alone, or on the name of the disk to copy it whole."));
}

static void
on_forget (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);

  forget_copied (w);
  update_views (w);
}

static void
on_copy_disk (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);
  MdDisk *disk = chosen_disk (w, _("Click on a disk first, then copy it."));

  if (disk != NULL)
    {
      w->selected_at = -1;
      copy_disk (w, disk);
    }
}

/* What the target would be after the paste: the partitions of the source,
 * where they are (or where the plan of the tool puts them), on a disk of
 * the size of the target. */
static MdDisk *
preview_of (const MdDisk *source, const MdDisk *target, const MdPlan *plan)
{
  MdDisk *preview = g_new0 (MdDisk, 1);
  guint   i;

  preview->name = g_strdup (target->name);
  preview->size = target->size;
  preview->sector = target->sector;
  preview->table = g_strdup (source->table);
  preview->removable = target->removable;
  preview->rotates = target->rotates;
  preview->bus = g_strdup (target->bus);
  preview->serial = g_strdup (target->serial);
  preview->model = g_strdup (target->model);
  preview->partitions = g_ptr_array_new ();
  for (i = 0; i < source->partitions->len; i++)
    {
      const MdPartition *from = g_ptr_array_index (source->partitions, i);
      MdPartition       *p = g_new0 (MdPartition, 1);
      const gchar       *digits = from->name + strlen (from->name);

      while (digits > from->name && g_ascii_isdigit (digits[-1]))
        digits--;
      p->name = g_strdup_printf ("%s%s%s", target->name,
                                 g_ascii_isdigit (target->name[strlen (target->name) - 1]) ? "p" : "",
                                 digits);
      p->number = from->number;
      p->start = from->start;
      p->size = from->size;
      /* laid out again: where and how large the tool says */
      if (md_plan_part (plan, from->number) != NULL)
        {
          p->start = md_plan_part (plan, from->number)->start;
          p->size = md_plan_part (plan, from->number)->size;
        }
      p->type = g_strdup (from->type);
      p->used = from->used;
      p->kind = g_strdup (from->kind);
      p->label = g_strdup (from->label);
      g_ptr_array_add (preview->partitions, p);
    }
  return preview;
}

static void
preview_free (gpointer data)
{
  MdDisk *d = data;
  guint   i;

  for (i = 0; i < d->partitions->len; i++)
    {
      MdPartition *p = g_ptr_array_index (d->partitions, i);

      g_free (p->name);
      g_free (p->type);
      g_free (p->kind);
      g_free (p->label);
      g_free (p);
    }
  g_ptr_array_unref (d->partitions);
  g_free (d->name);
  g_free (d->table);
  g_free (d->bus);
  g_free (d->serial);
  g_free (d->model);
  g_free (d);
}

static GtkWidget *
heading (const gchar *text)
{
  GtkWidget *label = gtk_label_new (NULL);
  gchar     *markup = g_markup_printf_escaped ("<b>%s</b>", text);

  gtk_label_set_markup (GTK_LABEL (label), markup);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  g_free (markup);
  return label;
}

static GtkWidget *
choice (GtkWidget *group, const gchar *title, const gchar *about)
{
  GtkWidget *radio = gtk_radio_button_new_from_widget (
      group != NULL ? GTK_RADIO_BUTTON (group) : NULL);
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *first = heading (title);
  GtkWidget *second = gtk_label_new (about);

  gtk_label_set_xalign (GTK_LABEL (second), 0);
  gtk_label_set_line_wrap (GTK_LABEL (second), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (second), 76);
  gtk_style_context_add_class (gtk_widget_get_style_context (second), "dim-label");
  gtk_box_pack_start (GTK_BOX (box), first, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), second, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (radio), box);
  return radio;
}

/* Can the partitions of this disk be changed? Says why not. */
static gboolean
can_be_changed (Window *w, const MdDisk *disk)
{
  const MdPartition *busy;

  if (disk->system)
    {
      say (w, GTK_MESSAGE_ERROR, _("That disk cannot be written"),
           _("The running system is on it. Start from another system (a rescue stick) to write on this disk."));
      return FALSE;
    }
  if ((busy = mounted_on (disk)) != NULL)
    {
      gchar *text = g_strdup_printf (_("%s is mounted on %s. Unmount it first (right click on it), then try again."),
                                     busy->name, busy->mount);

      say (w, GTK_MESSAGE_ERROR, _("That disk is in use"), text);
      g_free (text);
      return FALSE;
    }
  return TRUE;
}

/* The target as it will be with the partition pasted in that free space:
 * its own partitions, and the new one. */
static MdDisk *
preview_with (const MdDisk *target, const MdPartition *part, const MdSegment *space,
              gboolean grow)
{
  static const MdDisk nothing = { 0 };
  MdDisk      copy = nothing;
  MdDisk     *preview;
  MdPartition *p = g_new0 (MdPartition, 1);
  const guint64 mib = 1024 * 1024;
  guint        i, number = 1;

  /* preview_of takes the partitions of its first disk, the rest of its second */
  copy.partitions = target->partitions;
  copy.table = target->table != NULL ? target->table : "gpt";
  preview = preview_of (&copy, target, NULL);
  for (i = 0; i < target->partitions->len; i++)
    {
      const MdPartition *other = g_ptr_array_index (target->partitions, i);

      /* they keep what they are, where they are mounted too */
      ((MdPartition *) g_ptr_array_index (preview->partitions, i))->mount = NULL;
      if (other->number == (gint) number)
        {
          number++;
          i = (guint) -1;       /* from the first again */
        }
    }
  p->number = (gint) number;
  p->name = g_strdup_printf ("%s%s%u", target->name,
                             g_ascii_isdigit (target->name[strlen (target->name) - 1]) ? "p" : "",
                             number);
  p->start = MAX (mib, (space->start + mib - 1) / mib * mib);
  p->size = grow ? md_free_room (target, space) : part->size;
  p->type = g_strdup (part->type);
  p->used = part->used;
  p->kind = g_strdup (part->kind);
  p->label = g_strdup (part->label);
  for (i = 0; i < preview->partitions->len; i++)
    if (((MdPartition *) g_ptr_array_index (preview->partitions, i))->start > p->start)
      break;
  g_ptr_array_insert (preview->partitions, (gint) i, p);
  return preview;
}

static void
preview_show (GtkToggleButton *grow, gpointer data)
{
  GtkWidget         *holder = data;
  const MdDisk      *target = g_object_get_data (G_OBJECT (holder), "md-target");
  const MdPartition *part = g_object_get_data (G_OBJECT (holder), "md-part");
  const MdSegment   *space = g_object_get_data (G_OBJECT (holder), "md-space");
  MdDisk            *preview = preview_with (target, part, space,
                                             gtk_toggle_button_get_active (grow));
  GtkWidget         *view = md_disk_view_new (preview);

  gtk_container_foreach (GTK_CONTAINER (holder), destroy_child, NULL);
  g_object_set_data_full (G_OBJECT (view), "md-preview", preview, preview_free);
  md_disk_view_set_piece (view, (gint64) MAX ((guint64) 1024 * 1024,
                                             (space->start + 1024 * 1024 - 1) / (1024 * 1024) * (1024 * 1024)));
  gtk_box_pack_start (GTK_BOX (holder), view, FALSE, FALSE, 0);
  gtk_widget_show (view);
}

/* What the tool said of a partition in a space smaller than it is. */
typedef struct {
  gboolean fits;
  gboolean remade;          /* not made smaller: a new filesystem, its files copied */
  guint64  least, used;     /* bytes: how small it can be, what is in use */
  gchar   *reason;          /* when it does not fit, or NULL */
} Smaller;

static void paste_partition_box (Window *w, const MdPartition *part, MdDisk *source,
                                 MdDisk *target, MdSegment space, const Smaller *smaller);

/* The tool has measured the partition: the box of the paste, with its answer. */
static void
partition_planned (gint status, gpointer data)
{
  Window            *w = data;
  MdRun             *run = w->planning;
  MdDisk            *on = NULL;
  const MdPartition *part = copied_partition (w, &on);
  MdDisk            *target = disk_named (w, w->plan_target);
  Smaller            smaller = { FALSE, FALSE, 0, 0, NULL };
  gchar            **lines = g_strsplit (status == 0 ? md_run_output (run) : "", "\n", 2);
  gchar            **fields = g_strsplit (lines[0] != NULL ? lines[0] : "", "\t", -1);
  guint              n = g_strv_length (fields);

  if (n >= 6 && g_strcmp0 (fields[0], "plan") == 0 &&
      (g_strcmp0 (fields[1], "shrink") == 0 || g_strcmp0 (fields[1], "remake") == 0))
    {
      smaller.fits = TRUE;
      smaller.remade = g_strcmp0 (fields[1], "remake") == 0;
      smaller.least = g_ascii_strtoull (fields[4], NULL, 10);
      smaller.used = g_ascii_strtoull (fields[5], NULL, 10);
    }
  else if (n >= 5 && g_strcmp0 (fields[0], "plan") == 0 && g_strcmp0 (fields[1], "no") == 0)
    {
      /* it can be made smaller, not as small as this: the numbers, in our words */
      gchar *least = md_size_text (g_ascii_strtoull (fields[3], NULL, 10));
      gchar *used = md_size_text (g_ascii_strtoull (fields[4], NULL, 10));

      smaller.reason = g_strdup_printf (_("Made smaller, it needs %s at least: %s are in use, and its filesystem needs room to work in."),
                                        least, used);
      g_free (least);
      g_free (used);
    }
  else if (n >= 3 && g_strcmp0 (fields[0], "plan") == 0 && g_strcmp0 (fields[1], "no") == 0)
    smaller.reason = g_strdup (fields[2]);
  else
    smaller.reason = g_strdup (_("The tool could not measure it: it takes the manzolo-disk-clone of this same version."));
  g_strfreev (fields);
  g_strfreev (lines);

  w->planning = NULL;
  md_run_free (run);
  set_status (w, "");
  if (part != NULL && target != NULL && g_strcmp0 (part->name, w->plan_source) == 0)
    paste_partition_box (w, part, on, target, w->plan_space, &smaller);
  g_free (smaller.reason);
}

/* A partition that was copied, into the free space of the disk chosen. */
static void
paste_partition (Window *w, const MdPartition *part, MdDisk *source)
{
  MdDisk    *target = disk_named (w, w->selected);
  MdSegment  space;

  if (target == NULL)
    {
      say (w, GTK_MESSAGE_INFO, _("Choose where to paste"),
           _("Click on the free space of a disk, then Paste: the partition that was copied goes there."));
      return;
    }
  if (!can_be_changed (w, target))
    return;
  /* the free space that was clicked, or the first with room, or the largest */
  if (!chosen_piece (w, target, &space) || space.partition != NULL)
    if (!md_disk_free_for (target, part->size, &space) && md_free_room (target, &space) == 0)
      {
        gchar *what = partition_text (part), *size = md_size_text (part->size);
        gchar *text = g_strdup_printf (_("%s takes %s, and %s has no free space."), what, size,
                                       target->name);

        say (w, GTK_MESSAGE_ERROR, _("There is no room for it"), text);
        g_free (text);
        g_free (what);
        g_free (size);
        return;
      }
  /* A space smaller than the partition: the tool measures how small its
   * filesystem can be made, and the box is shown with what it says. */
  if (md_free_room (target, &space) < part->size)
    {
      static const MdRunCallbacks callbacks = { NULL, NULL, NULL, partition_planned };
      gchar *at = g_strdup_printf ("%" G_GUINT64_FORMAT, space.start);
      gchar *arguments[] = { "--plan", "--source", part->name, "--target", target->name,
                             "--at", at, NULL };

      g_free (w->plan_source);
      g_free (w->plan_target);
      w->plan_source = g_strdup (part->name);
      w->plan_target = g_strdup (target->name);
      w->plan_space = space;
      w->plan_space.partition = NULL;
      set_status (w, _("Measuring how small the partition can be made…"));
      w->planning = md_run_start (arguments, &callbacks, w, NULL);
      g_free (at);
      if (w->planning != NULL)
        return;
      set_status (w, "");
    }
  paste_partition_box (w, part, source, target, space, NULL);
}

static void
paste_partition_box (Window *w, const MdPartition *part, MdDisk *source, MdDisk *target,
                     MdSegment space, const Smaller *smaller)
{
  GtkWidget         *dialog, *box, *holder, *same, *grow, *keep, *label;
  gchar             *what = partition_text (part), *size = md_size_text (part->size);
  gchar             *text, *room_text;
  guint64            room;
  gint               answer;
  gboolean           keep_ids, grown;
  gboolean           shrinks;

  room = md_free_room (target, &space);
  room_text = md_size_text (room);
  shrinks = room < part->size && smaller != NULL && smaller->fits && smaller->least <= room;

  dialog = gtk_dialog_new_with_buttons (_("Paste a partition"), GTK_WINDOW (w->window),
                                        GTK_DIALOG_MODAL,
                                        _("_Cancel"), GTK_RESPONSE_CANCEL,
                                        _("C_ontinue"), GTK_RESPONSE_OK, NULL);
  gtk_widget_set_name (dialog, "md-paste-partition");
  box = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  gtk_container_set_border_width (GTK_CONTAINER (box), 14);
  gtk_box_set_spacing (GTK_BOX (box), 8);

  gtk_box_pack_start (GTK_BOX (box), heading (_("What is copied")), FALSE, FALSE, 0);
  text = part->label != NULL
      ? g_strdup_printf (_("%s “%s”, from %s"), what, part->label, md_disk_title (source))
      : g_strdup_printf (_("%s, from %s"), what, md_disk_title (source));
  label = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
  g_free (text);

  gtk_box_pack_start (GTK_BOX (box), heading (_("The disk it is written on, as it will be after")),
                      FALSE, FALSE, 0);
  holder = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  g_object_set_data (G_OBJECT (holder), "md-target", target);
  g_object_set_data (G_OBJECT (holder), "md-part", (gpointer) part);
  g_object_set_data (G_OBJECT (holder), "md-space", &space);
  gtk_box_pack_start (GTK_BOX (box), holder, FALSE, FALSE, 0);

  text = g_strdup_printf (_("A new partition is made in the free space. The others on %s are not touched."),
                          target->name);
  label = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 80);
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
  g_free (text);

  text = g_strdup_printf (_("The same size (%s)"), size);
  same = choice (NULL, text, _("The copy is as large as the original."));
  g_free (text);
  if (shrinks)
    {
      gchar *used = md_size_text (smaller->used), *about;

      text = g_strdup_printf (_("Made smaller: all the free space (%s)"), room_text);
      about = g_strcmp0 (part->type, "swap") == 0
          ? g_strdup (_("A swap area holds nothing to keep: a smaller one is made."))
          : smaller->remade
          ? g_strdup_printf (_("It fits: %s are in use. A filesystem of this kind cannot be made smaller: a new one is made, and every file is copied into it and compared; %s is only read."),
                             used, part->name)
          : g_strdup_printf (_("It fits: %s are in use. The filesystem is made smaller on the copy, with every file; %s is only read."),
                             used, part->name);
      grow = choice (same, text, about);
      g_free (about);
      g_free (used);
    }
  else
    {
      text = g_strdup_printf (_("All the free space (%s)"), room_text);
      grow = choice (same, text,
                     _("The partition takes all that space. An ext4 or an NTFS grows with it; the other kinds keep their size inside, and can be grown later."));
    }
  g_free (text);
  gtk_box_pack_start (GTK_BOX (box), same, FALSE, FALSE, 4);
  gtk_box_pack_start (GTK_BOX (box), grow, FALSE, FALSE, 0);
  g_signal_connect (grow, "toggled", G_CALLBACK (preview_show), holder);
  preview_show (GTK_TOGGLE_BUTTON (grow), holder);
  if (shrinks)
    {
      gtk_widget_set_sensitive (same, FALSE);
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (grow), TRUE);
    }
  else if (room < part->size + 1024 * 1024)
    gtk_widget_set_sensitive (grow, FALSE);

  keep = gtk_check_button_new ();
  {
    GtkWidget *inner = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *about = gtk_label_new (
        source == target
            ? _("Not on the same disk: the copy and the original would be taken one for the other.")
            : _("Only when the copy takes the place of the original. Two partitions with the same identifier (UUID) on one computer are taken one for the other: by default the copy gets a new one."));

    gtk_label_set_xalign (GTK_LABEL (about), 0);
    gtk_label_set_line_wrap (GTK_LABEL (about), TRUE);
    gtk_label_set_max_width_chars (GTK_LABEL (about), 76);
    gtk_style_context_add_class (gtk_widget_get_style_context (about), "dim-label");
    gtk_box_pack_start (GTK_BOX (inner), heading (_("Keep the identifiers of the original")),
                        FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (inner), about, FALSE, FALSE, 0);
    gtk_container_add (GTK_CONTAINER (keep), inner);
  }
  gtk_widget_set_name (keep, "md-keep");
  gtk_widget_set_name (grow, "md-grow");
  gtk_widget_set_sensitive (keep, source != target);
  gtk_box_pack_start (GTK_BOX (box), keep, FALSE, FALSE, 6);

  if (room < part->size && !shrinks)
    {
      GtkWidget *warning = gtk_label_new (NULL);
      gchar     *markup;

      text = smaller != NULL && smaller->reason != NULL
          ? g_strdup_printf (_("It does not fit: %s takes %s, and this free space is %s. %s"),
                             what, size, room_text, smaller->reason)
          : g_strdup_printf (_("It does not fit: %s takes %s, and this free space is %s."),
                             what, size, room_text);
      markup = g_markup_printf_escaped ("<span foreground=\"#c62828\"><b>%s</b></span>", text);
      gtk_label_set_markup (GTK_LABEL (warning), markup);
      gtk_label_set_xalign (GTK_LABEL (warning), 0);
      gtk_label_set_line_wrap (GTK_LABEL (warning), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (warning), 80);
      gtk_box_pack_start (GTK_BOX (box), warning, FALSE, FALSE, 4);
      gtk_widget_set_sensitive (same, FALSE);
      gtk_dialog_set_response_sensitive (GTK_DIALOG (dialog), GTK_RESPONSE_OK, FALSE);
      g_free (markup);
      g_free (text);
    }
  gtk_widget_show_all (box);
  answer = gtk_dialog_run (GTK_DIALOG (dialog));
  grown = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (grow));
  keep_ids = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (keep));
  gtk_widget_destroy (dialog);
  g_free (room_text);

  if (answer == GTK_RESPONSE_OK)
    {
      MdJob *job = md_job_new (MD_PARTITION);

      job->source = g_strdup (part->name);
      job->target = g_strdup (target->name);
      job->at = (gint64) space.start;
      job->grow = grown;
      job->keep_ids = keep_ids;
      md_window_start (w->window, job);
    }
  g_free (what);
  g_free (size);
}

/* The box of the paste of a disk. `plan`, or NULL: what the tool answered
 * when it was asked how the partitions can stand on a smaller disk. */
static void
paste_box (Window *w, MdDisk *source, MdDisk *target, const MdPlan *plan)
{
  MdDisk    *preview;
  GtkWidget *dialog, *box, *by_partition, *every_byte, *view, *label;
  MdFit      fit = md_fit (source, target->size);
  gint       answer;
  gboolean   keep_ids;
  gboolean   laid_out = plan != NULL && plan->kind == MD_PLAN_FIT;
  gboolean   refused = fit == MD_FIT_NO || (plan != NULL && plan->kind == MD_PLAN_NO) ||
                       (fit == MD_FIT_SHRINK && plan == NULL);

  dialog = gtk_dialog_new_with_buttons (_("Paste a disk"), GTK_WINDOW (w->window),
                                        GTK_DIALOG_MODAL,
                                        _("_Cancel"), GTK_RESPONSE_CANCEL,
                                        _("C_ontinue"), GTK_RESPONSE_OK, NULL);
  gtk_widget_set_name (dialog, "md-paste");
  box = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  gtk_container_set_border_width (GTK_CONTAINER (box), 14);
  gtk_box_set_spacing (GTK_BOX (box), 8);

  gtk_box_pack_start (GTK_BOX (box), heading (_("What is copied")), FALSE, FALSE, 0);
  view = md_disk_view_new (source);
  gtk_box_pack_start (GTK_BOX (box), view, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), heading (_("The disk it is written on, as it will be after")),
                      FALSE, FALSE, 0);
  preview = preview_of (source, target, laid_out ? plan : NULL);
  view = md_disk_view_new (preview);
  g_object_set_data_full (G_OBJECT (view), "md-preview", preview, preview_free);
  gtk_box_pack_start (GTK_BOX (box), view, FALSE, FALSE, 0);

  label = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 80);
  {
    gchar *text = g_strdup_printf (_("Everything that is on %s now is lost."), target->name);

    gtk_label_set_text (GTK_LABEL (label), text);
    g_free (text);
  }
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);

  if (laid_out)
    {
      /* which ones give up space, and how much */
      GString   *which = g_string_new (NULL);
      GtkWidget *note = gtk_label_new (NULL);
      gchar     *text, *markup;
      guint      i;

      for (i = 0; i < source->partitions->len; i++)
        {
          const MdPartition *p = g_ptr_array_index (source->partitions, i);
          const MdPlanPart  *part = md_plan_part (plan, p->number);

          if (part != NULL && part->shrunk)
            {
              gchar *was = md_size_text (part->was), *now = md_size_text (part->size);
              const gchar *name = strrchr (p->name, '/');

              if (which->len > 0)
                g_string_append (which, ", ");
              /* a partition, its size on the disk that is copied, its size after */
              g_string_append_printf (which, _("%s from %s to %s"),
                                      name != NULL ? name + 1 : p->name, was, now);
              g_free (was);
              g_free (now);
            }
        }
      if (which->len > 0)
        text = g_strdup_printf (_("This disk is smaller, so the partitions with data are made smaller: %s. They keep every file. The other partitions keep their size, and %s is not touched."),
                                which->str, source->name);
      else
        text = g_strdup_printf (_("This disk is smaller: the partitions are put one after the other, each of the size it has. %s is not touched."),
                                source->name);
      markup = g_markup_printf_escaped ("<b>%s</b>", text);
      gtk_label_set_markup (GTK_LABEL (note), markup);
      gtk_label_set_xalign (GTK_LABEL (note), 0);
      gtk_label_set_line_wrap (GTK_LABEL (note), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (note), 80);
      gtk_widget_set_name (note, "md-fit-note");
      gtk_box_pack_start (GTK_BOX (box), note, FALSE, FALSE, 4);
      g_free (markup);
      g_free (text);
      g_string_free (which, TRUE);
    }

  by_partition = choice (NULL, _("Partition by partition"),
                         _("Only what is in use is read, so it is faster. Names and identifiers (UUID) stay the same. The disk may be smaller: the partitions with data are then made smaller."));
  every_byte = choice (by_partition, _("Every byte"),
                       _("The whole disk is read, the free space too, and compared after. The disk written must be at least as large."));
  gtk_box_pack_start (GTK_BOX (box), by_partition, FALSE, FALSE, 4);
  gtk_box_pack_start (GTK_BOX (box), every_byte, FALSE, FALSE, 0);

  if (fit != MD_FIT_YES)
    gtk_widget_set_sensitive (every_byte, FALSE);
  if (refused)
    {
      GtkWidget *warning = gtk_label_new (NULL);
      gchar     *text, *markup;

      if (plan != NULL && plan->kind == MD_PLAN_NO)
        /* the reason is in the words of the tool */
        text = g_strdup_printf (_("It does not fit. %s"), plan->reason);
      else if (fit == MD_FIT_SHRINK)
        text = g_strdup (_("The tool could not be asked how the partitions can fit: it takes the rights of the administrator, and the manzolo-disk-clone of this same version."));
      else
        {
          gchar *least = md_size_text (md_disk_least (source));
          gchar *size = md_size_text (target->size);

          text = g_strdup_printf (_("It does not fit: even with the partitions made as small as what they hold, about %s are needed, and this disk has %s."), least, size);
          g_free (size);
          g_free (least);
        }
      markup = g_markup_printf_escaped ("<span foreground=\"#c62828\"><b>%s</b></span>", text);
      gtk_label_set_markup (GTK_LABEL (warning), markup);
      gtk_label_set_xalign (GTK_LABEL (warning), 0);
      gtk_label_set_line_wrap (GTK_LABEL (warning), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (warning), 80);
      gtk_widget_set_name (warning, "md-fit-refused");
      gtk_box_pack_start (GTK_BOX (box), warning, FALSE, FALSE, 4);
      gtk_widget_set_sensitive (by_partition, FALSE);
      gtk_dialog_set_response_sensitive (GTK_DIALOG (dialog), GTK_RESPONSE_OK, FALSE);
      g_free (markup);
      g_free (text);
    }
  gtk_widget_show_all (box);
  answer = gtk_dialog_run (GTK_DIALOG (dialog));
  keep_ids = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (by_partition));
  gtk_widget_destroy (dialog);

  if (answer == GTK_RESPONSE_OK)
    {
      MdJob *job = md_job_new (MD_DISK_TO_DISK);

      job->source = g_strdup (source->name);
      job->target = g_strdup (target->name);
      job->keep_ids = keep_ids;
      md_window_start (w->window, job);
    }
}

/* The tool has said how the disk that is copied can stand on the smaller
 * one: the box of the paste is shown with that. */
static void
planned (gint status, gpointer data)
{
  Window *w = data;
  MdRun  *run = w->planning;
  MdPlan *plan = status == 0 ? md_plan_parse (md_run_output (run)) : NULL;
  MdDisk *source = disk_named (w, w->plan_source);
  MdDisk *target = disk_named (w, w->plan_target);
  guint   i;

  /* a plan that does not say where every partition goes, or puts one
   * beyond the end of the disk, is not shown as one */
  for (i = 0; plan != NULL && plan->kind == MD_PLAN_FIT && source != NULL && target != NULL &&
              i < source->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (source->partitions, i);
      const MdPlanPart  *part = md_plan_part (plan, p->number);

      if (part == NULL || part->size == 0 || part->size > target->size ||
          part->start > target->size - part->size)
        g_clear_pointer (&plan, md_plan_free);
    }

  w->planning = NULL;
  md_run_free (run);
  set_status (w, "");
  if (source != NULL && target != NULL)
    paste_box (w, source, target, plan);
  md_plan_free (plan);
}

static void
paste (Window *w)
{
  MdDisk *source = copied_disk (w);
  MdDisk *target = disk_named (w, w->selected);

  {
    MdDisk            *on = NULL;
    const MdPartition *part = copied_partition (w, &on);

    if (part != NULL)
      {
        paste_partition (w, part, on);
        return;
      }
  }
  if (source == NULL)
    {
      say (w, GTK_MESSAGE_INFO, _("Nothing is copied"),
           _("Click on the disk to copy, then Copy; then click on the disk to write, and Paste."));
      return;
    }
  if (target == NULL || target == source)
    {
      say (w, GTK_MESSAGE_INFO, _("Choose the disk to write on"),
           _("Click on another disk, then Paste: the one that was copied goes on it."));
      return;
    }
  if (target->system)
    {
      say (w, GTK_MESSAGE_ERROR, _("That disk cannot be written"),
           _("The running system is on it. Start from another system (a rescue stick) to write on this disk."));
      return;
    }
  /* The partitions do not end before the end of this disk, but could when
   * made smaller: the tool measures them, and says how they would stand. */
  if (md_fit (source, target->size) == MD_FIT_SHRINK)
    {
      static const MdRunCallbacks callbacks = { NULL, NULL, NULL, planned };
      gchar *arguments[] = { "--plan", "--source", source->name, "--target", target->name, NULL };

      g_free (w->plan_source);
      g_free (w->plan_target);
      w->plan_source = g_strdup (source->name);
      w->plan_target = g_strdup (target->name);
      set_status (w, _("Measuring how small the partitions can be made…"));
      w->planning = md_run_start (arguments, &callbacks, w, NULL);
      if (w->planning != NULL)
        return;
      set_status (w, "");
    }
  paste_box (w, source, target, NULL);
}

static void
on_paste (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  paste (state_of (data));
}

static void entry_limit (GtkWidget *entry, gint limit, gboolean utf16);
static GtkWidget *row (GtkGrid *grid, gint at, const gchar *title, GtkWidget *widget);

/* ---- mounting, unmounting, disconnecting -------------------------------- */

/* Done by udisks, as the person at the keyboard: where a password is needed
 * it is udisks that asks. One command after the other, up to the first that
 * fails; then the disks are read again. */
typedef struct {
  Window    *w;
  GPtrArray *commands;      /* of gchar **: the arguments after the program */
  guint      at;
  gchar     *said;          /* by the last one */
} Chore;

static void chore_next (Chore *chore);

/* Something stands on that partition or on its disk (a volume of the device
 * mapper, a loop): so does a system started from a file that is on it, as
 * one started from a Ventoy disk. */
static gboolean
stood_on (Window *w, const gchar *device)
{
  gchar       *base = g_path_get_basename (device);
  gchar       *link = g_build_filename (md_sys_root (), "class/block", base, NULL);
  gchar       *real = g_file_read_link (link, NULL);
  gchar       *paths[2] = { g_build_filename (link, "holders", NULL), NULL };
  gchar       *mark = g_build_filename (link, "partition", NULL);
  gchar       *loops = g_build_filename (md_sys_root (), "block", NULL);
  const gchar *mount = NULL, *name;
  GDir        *dir;
  gboolean     found = FALSE;
  guint        i, j;

  /* a file of it that is used as a disk (a loop): where it is mounted says so */
  for (i = 0; w->disks != NULL && i < w->disks->len; i++)
    {
      const MdDisk *disk = g_ptr_array_index (w->disks, i);

      for (j = 0; j < disk->partitions->len; j++)
        {
          const MdPartition *p = g_ptr_array_index (disk->partitions, j);

          if (g_strcmp0 (p->name, device) == 0)
            mount = p->mount;
        }
    }
  dir = mount != NULL ? g_dir_open (loops, 0, NULL) : NULL;
  while (dir != NULL && !found && (name = g_dir_read_name (dir)) != NULL)
    {
      gchar *file = g_build_filename (loops, name, "loop", "backing_file", NULL), *backing = NULL;

      if (g_str_has_prefix (name, "loop") && g_file_get_contents (file, &backing, NULL, NULL))
        found = g_str_has_prefix (backing, mount) &&
                (backing[strlen (mount)] == '/' || g_str_has_suffix (mount, "/"));
      g_free (backing);
      g_free (file);
    }
  if (dir != NULL)
    g_dir_close (dir);
  g_free (loops);

  /* ../../devices/…/sdd/sdd1: the disk is the folder it is in */
  if (real != NULL && g_file_test (mark, G_FILE_TEST_EXISTS))
    {
      gchar *whole = g_path_get_dirname (real), *disk = g_path_get_basename (whole);

      paths[1] = g_build_filename (md_sys_root (), "class/block", disk, "holders", NULL);
      g_free (whole);
      g_free (disk);
    }
  for (i = 0; i < 2 && !found; i++)
    {
      dir = paths[i] != NULL ? g_dir_open (paths[i], 0, NULL) : NULL;
      found = dir != NULL && g_dir_read_name (dir) != NULL;
      if (dir != NULL)
        g_dir_close (dir);
    }
  g_free (mark);
  g_free (paths[0]);
  g_free (paths[1]);
  g_free (real);
  g_free (link);
  g_free (base);
  return found;
}

/* udisks says "target is busy" and no more: what it means, and what to do.
 * Its own words come after, for who wants them. NULL: not that problem. */
static gchar *
busy_text (Window *w, const gchar *problem)
{
  const gchar *at = strstr (problem, "/dev/");
  gchar       *device, *text;
  gsize        n;

  if (strstr (problem, "DeviceBusy") == NULL && strstr (problem, "is busy") == NULL)
    return NULL;
  n = at != NULL ? strcspn (at, ": \n") : 0;
  device = n > 0 ? g_strndup (at, n) : g_strdup (_("That partition"));
  if (n > 0 && stood_on (w, device))
    text = g_strdup_printf (_("%s is in use, and cannot be unmounted now.\n\nSomething that is running stands on it. That is so when this system was started from a file on that disk, as from a Ventoy disk: then it stays in use until the computer is shut down. Shut down, and unplug it after.\n\nWhat the system said: %s"),
                            device, problem);
  else
    text = g_strdup_printf (_("%s is in use, and cannot be unmounted now.\n\nA program has one of its files or folders open: a file manager showing it, a terminal standing in one of its folders, a copy still going. Close it, then try again.\n\nWhat the system said: %s"),
                            device, problem);
  g_free (device);
  return text;
}

static void
chore_end (Chore *chore, const gchar *problem)
{
  Window *w = chore->w;
  gchar  *busy = problem != NULL ? busy_text (w, problem) : NULL;

  w->chore = NULL;
  if (busy != NULL)
    {
      say (w, GTK_MESSAGE_ERROR, _("It is in use"), busy);
      g_free (busy);
    }
  else if (problem != NULL)
    say (w, GTK_MESSAGE_ERROR, _("It could not be done"), problem);
  else if (chore->said != NULL && chore->said[0] != '\0')
    {
      g_free (w->after);
      w->after = g_strdup (chore->said);
    }
  g_ptr_array_unref (chore->commands);
  g_free (chore->said);
  g_free (chore);
  md_window_refresh (w->window);
}

static void
chore_done (GObject *source, GAsyncResult *result, gpointer data)
{
  Chore       *chore = data;
  GSubprocess *process = G_SUBPROCESS (source);
  gchar       *out = NULL, *err = NULL;

  g_subprocess_communicate_utf8_finish (process, result, &out, &err, NULL);
  g_free (chore->said);
  chore->said = g_strstrip (g_strdup (out != NULL ? out : ""));
  if (!g_subprocess_get_successful (process))
    chore_end (chore, err != NULL && err[0] != '\0' ? g_strstrip (err) : chore->said);
  else
    chore_next (chore);
  g_free (out);
  g_free (err);
  g_object_unref (process);
}

static void
chore_next (Chore *chore)
{
  const gchar *program = g_getenv ("MANZOLO_DISKS_UDISKS");
  GPtrArray   *argv;
  GSubprocess *process;
  GError      *error = NULL;
  gchar      **arguments;

  if (chore->at >= chore->commands->len)
    {
      chore_end (chore, NULL);
      return;
    }
  arguments = g_ptr_array_index (chore->commands, chore->at++);
  argv = g_ptr_array_new ();
  g_ptr_array_add (argv, (gpointer) (program != NULL ? program : "udisksctl"));
  for (; *arguments != NULL; arguments++)
    g_ptr_array_add (argv, *arguments);
  g_ptr_array_add (argv, NULL);
  process = g_subprocess_newv ((const gchar * const *) argv->pdata,
                               G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
                               &error);
  g_ptr_array_unref (argv);
  if (process == NULL)
    {
      g_clear_error (&error);
      chore_end (chore, _("udisksctl is not installed: it is the program that mounts and disconnects.\n\nIts package is udisks2."));
      return;
    }
  g_subprocess_communicate_utf8_async (process, NULL, NULL, chore_done, chore);
}

static Chore *
chore_new (Window *w)
{
  Chore *chore = g_new0 (Chore, 1);

  chore->w = w;
  chore->commands = g_ptr_array_new_with_free_func ((GDestroyNotify) g_strfreev);
  return chore;
}

static void
chore_add (Chore *chore, const gchar *verb, const gchar *device)
{
  gchar **arguments = g_new0 (gchar *, 4);

  arguments[0] = g_strdup (verb);
  arguments[1] = g_strdup ("-b");
  arguments[2] = g_strdup (device);
  g_ptr_array_add (chore->commands, arguments);
}

static void
chore_start (Chore *chore, const gchar *status)
{
  chore->w->chore = chore;
  set_status (chore->w, status);
  chore_next (chore);
}

/* The partition that is chosen, and its disk; says what to do when none is. */
static const MdPartition *
chosen_partition (Window *w, MdDisk **on)
{
  MdDisk   *disk = disk_named (w, w->selected);
  MdSegment piece;

  if (disk != NULL && chosen_piece (w, disk, &piece) && piece.partition != NULL)
    {
      *on = disk;
      return piece.partition;
    }
  say (w, GTK_MESSAGE_INFO, _("No partition is chosen"),
       _("Click on a partition first."));
  return NULL;
}

static void
on_mount (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window            *w = state_of (data);
  MdDisk            *disk;
  const MdPartition *p;
  Chore             *chore;

  if (md_window_is_busy (data) || (p = chosen_partition (w, &disk)) == NULL)
    return;
  if (p->mount != NULL)
    {
      gchar *text = g_strdup_printf (_("%s is mounted on %s."), p->name, p->mount);

      say (w, GTK_MESSAGE_INFO, _("It is mounted already"), text);
      g_free (text);
      return;
    }
  chore = chore_new (w);
  chore_add (chore, "mount", p->name);
  chore_start (chore, _("Mounting…"));
}

static void
on_unmount (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window            *w = state_of (data);
  MdDisk            *disk;
  const MdPartition *p;
  Chore             *chore;

  if (md_window_is_busy (data) || (p = chosen_partition (w, &disk)) == NULL)
    return;
  if (p->mount == NULL)
    {
      say (w, GTK_MESSAGE_INFO, _("It is not mounted"), NULL);
      return;
    }
  chore = chore_new (w);
  chore_add (chore, "unmount", p->name);
  chore_start (chore, _("Unmounting…"));
}

/* Everything of the disk unmounted, then the disk switched off: it can be
 * unplugged, and is no longer shown. */
static void
on_eject (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);
  MdDisk *disk = chosen_disk (w, _("Click on a disk first."));
  Chore  *chore;
  guint   i;

  if (md_window_is_busy (data) || disk == NULL)
    return;
  if (!can_be_unplugged (disk))
    {
      say (w, GTK_MESSAGE_ERROR, _("That disk cannot be disconnected"),
           disk->system ? _("The running system is on it.")
                        : _("It is inside the computer: only a USB disk is switched off."));
      return;
    }
  if (was_replaced (w, disk->name))
    {
      say_replaced (w);
      md_window_refresh (w->window);
      return;
    }
  chore = chore_new (w);
  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);

      if (p->mount != NULL)
        chore_add (chore, "unmount", p->name);
    }
  chore_add (chore, "power-off", disk->name);
  chore_start (chore, _("Disconnecting…"));
}

/* ---- one partition: new, deleted, changed -------------------------------- */

static const struct { const gchar *fs, *name; gint label; } filesystems[] = {
  { "ext4", "ext4 (Linux)", 16 }, { "ntfs", "NTFS (Windows)", 32 },
  { "vfat", "FAT32", 11 }, { "exfat", "exFAT", 15 }, { "btrfs", "Btrfs", 255 },
  { "xfs", "XFS", 12 }, { "swap", "swap", 15 }, { "none", NULL, 0 },
};

static gint
label_length (const gchar *fs)
{
  guint i;

  for (i = 0; fs != NULL && i < G_N_ELEMENTS (filesystems); i++)
    if (strcmp (filesystems[i].fs, fs) == 0)
      return filesystems[i].label;
  return 0;
}

/* The box of a new partition: what its fields are, for when one changes. */
typedef struct {
  const MdDisk *target;
  MdSegment     space;
  guint64       room;
  GtkWidget    *holder, *fs, *label, *size, *view;
  gboolean      dragging;
  gdouble       left, right;   /* of the room, in the drawing, while dragging */
} NewBox;

/* The size with the mouse: the right edge of the new partition goes where the
 * pointer is, between the beginning of the room and its end. */
static void
new_size_at (NewBox *box, gdouble x)
{
  gdouble low, most, step, share, megabytes;

  gtk_spin_button_get_range (GTK_SPIN_BUTTON (box->size), &low, &most);
  share = CLAMP ((x - box->left) / MAX (1.0, box->right - box->left), 0.0, 1.0);
  step = most > 20000 ? 100 : most > 2000 ? 10 : 1;
  /* the end of the room is all of it, to the last megabyte */
  megabytes = share > 0.99 ? most : MAX (low, floor (share * most / step + 0.5) * step);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (box->size), megabytes);
}

static gboolean
new_pressed (GtkWidget *view, GdkEventButton *event, gpointer data)
{
  NewBox *box = data;
  gdouble left, edge, right, middle;

  if (event->button != 1 || event->type != GDK_BUTTON_PRESS ||
      md_disk_view_segment_at (view, event->x, event->y) == NULL ||
      !md_disk_view_piece_span (view, &left, &edge, &right, &middle) ||
      event->x < left || event->x > right)
    return FALSE;
  box->dragging = TRUE;
  box->left = left;
  box->right = right;
  new_size_at (box, event->x);
  return TRUE;
}

static gboolean
new_moved (GtkWidget *view, GdkEventMotion *event, gpointer data)
{
  NewBox    *box = data;
  gdouble    left, edge, right, middle;
  GdkCursor *cursor = NULL;

  if (box->dragging)
    {
      new_size_at (box, event->x);
      return TRUE;
    }
  /* over the edge that can be taken, the pointer says so */
  if (md_disk_view_segment_at (view, event->x, event->y) != NULL &&
      md_disk_view_piece_span (view, &left, &edge, &right, &middle) &&
      fabs (event->x - edge) <= 6)
    cursor = gdk_cursor_new_from_name (gtk_widget_get_display (view), "col-resize");
  gdk_window_set_cursor (gtk_widget_get_window (view), cursor);
  g_clear_object (&cursor);
  return FALSE;
}

static gboolean
new_released (GtkWidget *view, GdkEventButton *event, gpointer data)
{
  NewBox *box = data;

  box->dragging = FALSE;
  return FALSE;
}

static void
new_changed (GtkWidget *widget, gpointer data)
{
  NewBox      *box = data;
  gint         chosen = gtk_combo_box_get_active (GTK_COMBO_BOX (box->fs));
  MdPartition  part = { 0 };
  MdDisk      *preview;
  GtkWidget   *view;
  gdouble      megabytes = gtk_spin_button_get_value (GTK_SPIN_BUTTON (box->size));

  if (chosen < 0)
    return;
  gtk_widget_set_sensitive (box->label, filesystems[chosen].label > 0);
  entry_limit (box->label, filesystems[chosen].label, FALSE);
  part.type = (gchar *) (filesystems[chosen].label > 0 ? filesystems[chosen].fs : NULL);
  part.label = (gchar *) gtk_entry_get_text (GTK_ENTRY (box->label));
  if (part.label[0] == '\0' || filesystems[chosen].label == 0)
    part.label = NULL;
  part.size = MIN (box->room, (guint64) (megabytes * 1000 * 1000));
  preview = preview_with (box->target, &part, &box->space, FALSE);
  /* the same drawing all along: the mouse may be holding its edge */
  if (box->view != NULL)
    {
      md_disk_view_set_disk (box->view, preview);
      g_object_set_data_full (G_OBJECT (box->view), "md-preview", preview, preview_free);
      return;
    }
  box->view = view = md_disk_view_new (preview);
  g_object_set_data_full (G_OBJECT (view), "md-preview", preview, preview_free);
  md_disk_view_set_piece (view, (gint64) MAX ((guint64) 1024 * 1024,
                                             (box->space.start + 1024 * 1024 - 1) / (1024 * 1024) * (1024 * 1024)));
  gtk_widget_add_events (view, GDK_POINTER_MOTION_MASK | GDK_BUTTON_RELEASE_MASK);
  g_signal_connect (view, "button-press-event", G_CALLBACK (new_pressed), box);
  g_signal_connect (view, "motion-notify-event", G_CALLBACK (new_moved), box);
  g_signal_connect (view, "button-release-event", G_CALLBACK (new_released), box);
  gtk_box_pack_start (GTK_BOX (box->holder), view, FALSE, FALSE, 0);
  gtk_widget_show (view);
}

static void
on_new_partition (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window    *w = state_of (data);
  MdDisk    *target = chosen_disk (w, _("Click on the free space of a disk first."));
  NewBox     box = { 0 };
  GtkWidget *dialog, *content, *grid, *label;
  gchar     *text, *room_text;
  gdouble    most;
  gint       answer, chosen;

  if (md_window_is_busy (data) || target == NULL || !can_be_changed (w, target))
    return;
  /* the free space that was clicked, or the first there is */
  if (!chosen_piece (w, target, &box.space) || box.space.partition != NULL)
    md_disk_free_for (target, 1024 * 1024, &box.space);
  box.room = md_free_room (target, &box.space);
  if (box.room < 1024 * 1024)
    {
      text = g_strdup_printf (_("%s has no free space: delete a partition first, or choose another disk."),
                              target->name);
      say (w, GTK_MESSAGE_ERROR, _("There is no room for it"), text);
      g_free (text);
      return;
    }
  box.target = target;
  most = floor ((gdouble) box.room / 1e6);

  dialog = gtk_dialog_new_with_buttons (_("New partition"), GTK_WINDOW (w->window),
                                        GTK_DIALOG_MODAL,
                                        _("_Cancel"), GTK_RESPONSE_CANCEL,
                                        _("C_ontinue"), GTK_RESPONSE_OK, NULL);
  gtk_widget_set_name (dialog, "md-new-partition");
  content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  gtk_container_set_border_width (GTK_CONTAINER (content), 14);
  gtk_box_set_spacing (GTK_BOX (content), 8);
  gtk_box_pack_start (GTK_BOX (content), heading (_("The disk, as it will be after")),
                      FALSE, FALSE, 0);
  box.holder = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (content), box.holder, FALSE, FALSE, 0);

  grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
  box.fs = gtk_combo_box_text_new ();
  for (chosen = 0; chosen < (gint) G_N_ELEMENTS (filesystems); chosen++)
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (box.fs),
                                    filesystems[chosen].name != NULL
                                        ? filesystems[chosen].name : _("No filesystem"));
  gtk_combo_box_set_active (GTK_COMBO_BOX (box.fs), 0);
  box.label = gtk_entry_new ();
  gtk_widget_set_name (box.label, "md-label");
  gtk_entry_set_activates_default (GTK_ENTRY (box.label), TRUE);
  box.size = gtk_spin_button_new_with_range (1, most, 100);
  gtk_widget_set_name (box.size, "md-size");
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (box.size), most);
  row (GTK_GRID (grid), 0, _("Filesystem"), box.fs);
  row (GTK_GRID (grid), 1, _("Label"), box.label);
  {
    GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);

    room_text = md_size_text (box.room);
    text = g_strdup_printf (_("MB, of %s free"), room_text);
    label = gtk_label_new (text);
    gtk_style_context_add_class (gtk_widget_get_style_context (label), "dim-label");
    gtk_box_pack_start (GTK_BOX (line), box.size, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (line), label, FALSE, FALSE, 0);
    row (GTK_GRID (grid), 2, _("Size"), line);
    g_free (text);
    g_free (room_text);
  }
  gtk_box_pack_start (GTK_BOX (content), grid, FALSE, FALSE, 4);
  text = g_strdup_printf (_("The other partitions of %s are not touched."), target->name);
  label = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_box_pack_start (GTK_BOX (content), label, FALSE, FALSE, 0);
  g_free (text);
  label = gtk_label_new (_("The size with the mouse, too: drag the right edge of the new partition in the drawing."));
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 60);
  gtk_style_context_add_class (gtk_widget_get_style_context (label), "dim-label");
  gtk_box_pack_end (GTK_BOX (box.holder), label, FALSE, FALSE, 0);
  g_signal_connect (box.fs, "changed", G_CALLBACK (new_changed), &box);
  g_signal_connect (box.label, "changed", G_CALLBACK (new_changed), &box);
  g_signal_connect (box.size, "value-changed", G_CALLBACK (new_changed), &box);
  new_changed (NULL, &box);
  gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
  gtk_widget_show_all (content);
  answer = gtk_dialog_run (GTK_DIALOG (dialog));
  chosen = gtk_combo_box_get_active (GTK_COMBO_BOX (box.fs));
  if (answer == GTK_RESPONSE_OK && chosen >= 0)
    {
      MdJob  *job = md_job_new (MD_NEW_PARTITION);
      gdouble megabytes = gtk_spin_button_get_value (GTK_SPIN_BUTTON (box.size));

      job->target = g_strdup (target->name);
      job->at = (gint64) box.space.start;
      /* all of it, to its last byte, unless less was asked */
      if (megabytes < most)
        job->size = (gint64) (megabytes * 1000 * 1000);
      job->fs = g_strdup (filesystems[chosen].fs);
      if (filesystems[chosen].label > 0)
        {
          /* a FAT takes capital letters only */
          job->label = strcmp (job->fs, "vfat") == 0
              ? g_utf8_strup (gtk_entry_get_text (GTK_ENTRY (box.label)), -1)
              : g_strdup (gtk_entry_get_text (GTK_ENTRY (box.label)));
        }
      gtk_widget_destroy (dialog);
      md_window_start (w->window, job);
    }
  else
    gtk_widget_destroy (dialog);
}

static void
on_delete_partition (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window            *w = state_of (data);
  MdDisk            *disk;
  const MdPartition *p;
  MdJob             *job;

  if (md_window_is_busy (data) || (p = chosen_partition (w, &disk)) == NULL ||
      !can_be_changed (w, disk))
    return;
  /* the tool asks, with what is lost in its words */
  job = md_job_new (MD_DELETE_PARTITION);
  job->source = g_strdup (p->name);
  job->target = g_strdup (disk->name);
  md_window_start (w->window, job);
}

static void
on_edit_partition (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window            *w = state_of (data);
  MdDisk            *disk;
  const MdPartition *p;
  GtkWidget         *dialog, *content, *grid, *label, *name, *about;
  gchar             *what;
  gint               answer, length;
  gboolean           gpt;

  if (md_window_is_busy (data) || (p = chosen_partition (w, &disk)) == NULL ||
      !can_be_changed (w, disk))
    return;
  length = label_length (p->type);
  gpt = g_strcmp0 (disk->table, "gpt") == 0;

  dialog = gtk_dialog_new_with_buttons (_("Change a partition"), GTK_WINDOW (w->window),
                                        GTK_DIALOG_MODAL,
                                        _("_Cancel"), GTK_RESPONSE_CANCEL,
                                        _("C_ontinue"), GTK_RESPONSE_OK, NULL);
  gtk_widget_set_name (dialog, "md-edit-partition");
  content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  gtk_container_set_border_width (GTK_CONTAINER (content), 14);
  gtk_box_set_spacing (GTK_BOX (content), 8);
  what = partition_text (p);
  gtk_box_pack_start (GTK_BOX (content), heading (what), FALSE, FALSE, 0);
  g_free (what);
  grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
  label = gtk_entry_new ();
  gtk_widget_set_name (label, "md-label");
  gtk_entry_set_text (GTK_ENTRY (label), p->label != NULL ? p->label : "");
  entry_limit (label, length, FALSE);
  gtk_entry_set_activates_default (GTK_ENTRY (label), TRUE);
  gtk_widget_set_sensitive (label, length > 0);
  name = gtk_entry_new ();
  gtk_widget_set_name (name, "md-name");
  gtk_entry_set_text (GTK_ENTRY (name), p->part_name != NULL ? p->part_name : "");
  entry_limit (name, 36, TRUE);
  gtk_entry_set_activates_default (GTK_ENTRY (name), TRUE);
  gtk_widget_set_sensitive (name, gpt);
  row (GTK_GRID (grid), 0, _("Label of the filesystem"), label);
  row (GTK_GRID (grid), 1, _("Name of the partition"), name);
  gtk_box_pack_start (GTK_BOX (content), grid, FALSE, FALSE, 4);
  about = gtk_label_new (_("The label is what a file manager shows for it. The name is written in the partition table (GPT only). What is in the partition is not touched; its size is not changed here."));
  gtk_label_set_xalign (GTK_LABEL (about), 0);
  gtk_label_set_line_wrap (GTK_LABEL (about), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (about), 64);
  gtk_style_context_add_class (gtk_widget_get_style_context (about), "dim-label");
  gtk_box_pack_start (GTK_BOX (content), about, FALSE, FALSE, 0);
  gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
  gtk_widget_show_all (content);
  answer = gtk_dialog_run (GTK_DIALOG (dialog));
  if (answer == GTK_RESPONSE_OK)
    {
      MdJob *job = md_job_new (MD_EDIT_PARTITION);
      gchar *new_label = g_strcmp0 (p->type, "vfat") == 0
          ? g_utf8_strup (gtk_entry_get_text (GTK_ENTRY (label)), -1)
          : g_strdup (gtk_entry_get_text (GTK_ENTRY (label)));
      const gchar *new_name = gtk_entry_get_text (GTK_ENTRY (name));

      job->source = g_strdup (p->name);
      job->target = g_strdup (disk->name);
      /* only what was changed is told */
      if (length > 0 && strcmp (new_label, p->label != NULL ? p->label : "") != 0)
        job->label = g_strdup (new_label);
      if (gpt && strcmp (new_name, p->part_name != NULL ? p->part_name : "") != 0)
        job->part_name = g_strdup (new_name);
      g_free (new_label);
      gtk_widget_destroy (dialog);
      if (job->label != NULL || job->part_name != NULL)
        md_window_start (w->window, job);
      else
        {
          md_job_free (job);
          set_status (w, _("Nothing was changed."));
        }
    }
  else
    gtk_widget_destroy (dialog);
}

/* ---- images ------------------------------------------------------------- */

static const struct { const gchar *format, *extension, *name; } formats[] = {
  { "qcow2", "qcow2", N_("QCOW2 — QEMU, virt-manager") },
  { "vpc", "vhd", N_("VHD — Hyper-V, Ventoy") },
  { "vmdk", "vmdk", N_("VMDK — VMware") },
  { "vdi", "vdi", N_("VDI — VirtualBox") },
  { "raw", "raw", N_("RAW — a plain image, no format") },
};

/* The name follows the format: x.qcow2 chosen as VHD is x.vhd. */
static void
format_changed (GtkComboBox *combo, gpointer data)
{
  GtkEntry    *entry = data;
  gint         active = gtk_combo_box_get_active (combo);
  const gchar *name = gtk_entry_get_text (entry);
  const gchar *dot = strrchr (name, '.');
  gchar       *base, *renamed;

  if (active < 0)
    return;
  base = dot != NULL ? g_strndup (name, dot - name) : g_strdup (name);
  renamed = g_strdup_printf ("%s.%s", base, formats[active].extension);
  gtk_entry_set_text (entry, renamed);
  g_free (renamed);
  g_free (base);
}

static GtkWidget *
row (GtkGrid *grid, gint at, const gchar *title, GtkWidget *widget)
{
  GtkWidget *label = gtk_label_new (title);

  gtk_label_set_xalign (GTK_LABEL (label), 1);
  gtk_grid_attach (grid, label, 0, at, 1, 1);
  gtk_widget_set_hexpand (widget, TRUE);
  gtk_grid_attach (grid, widget, 1, at, 1, 1);
  return widget;
}

/* The box that asks where a new image goes. `disk` for an image of a disk,
 * `part` for one of that partition of it alone, `image` for another image of
 * an image. */
static void
new_image (Window *w, const MdDisk *disk, const MdPartition *part, const gchar *image)
{
  GtkWidget *dialog, *box, *grid, *folder, *name, *format, *smart = NULL, *full = NULL;
  GDateTime *now = g_date_time_new_now_local ();
  gchar     *stamp = g_date_time_format (now, "%Y%m%d_%H%M%S");
  gchar     *suggested, *short_name = NULL;
  guint      i;

  dialog = gtk_dialog_new_with_buttons (part != NULL ? _("An image of a partition") :
                                        disk != NULL ? _("An image of a disk") : _("Another image of an image"),
                                        GTK_WINDOW (w->window), GTK_DIALOG_MODAL,
                                        _("_Cancel"), GTK_RESPONSE_CANCEL,
                                        _("C_ontinue"), GTK_RESPONSE_OK, NULL);
  gtk_widget_set_name (dialog, "md-image");
  box = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  gtk_container_set_border_width (GTK_CONTAINER (box), 14);
  gtk_box_set_spacing (GTK_BOX (box), 10);

  if (disk != NULL)
    {
      GtkWidget *view = md_disk_view_new (disk);

      if (part != NULL)
        md_disk_view_set_copied_partition (view, part->name);
      gtk_box_pack_start (GTK_BOX (box), view, FALSE, FALSE, 0);
    }
  else
    {
      GtkWidget *label = gtk_label_new (image);

      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
      gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
    }

  grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 10);
  gtk_box_pack_start (GTK_BOX (box), grid, FALSE, FALSE, 0);

  format = gtk_combo_box_text_new ();
  for (i = 0; i < G_N_ELEMENTS (formats); i++)
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (format), _(formats[i].name));
  gtk_combo_box_set_active (GTK_COMBO_BOX (format), 0);
  row (GTK_GRID (grid), 0, _("Format"), format);

  folder = gtk_file_chooser_button_new (_("Where the image goes"),
                                        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
  if (image != NULL)
    {
      gchar *dir = g_path_get_dirname (image);

      gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (folder), dir);
      g_free (dir);
    }
  else
    gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (folder), g_get_home_dir ());
  row (GTK_GRID (grid), 1, _("Folder"), folder);

  name = gtk_entry_new ();
  short_name = part != NULL ? g_path_get_basename (part->name) : NULL;
  suggested = g_strdup_printf ("%s_%s.qcow2", part != NULL ? short_name :
                               disk != NULL ? "clone" : "copy", stamp);
  g_free (short_name);
  gtk_entry_set_text (GTK_ENTRY (name), suggested);
  gtk_entry_set_activates_default (GTK_ENTRY (name), TRUE);
  row (GTK_GRID (grid), 2, _("Name"), name);
  g_signal_connect (format, "changed", G_CALLBACK (format_changed), name);

  if (part != NULL)
    {
      gchar     *size = md_size_text (part->size);
      gchar     *text = g_strdup_printf (
          _("The image is a small disk with a partition table and %s alone (%s), with its identifiers. "
            "Of ext and NTFS only what is in use is read. It can be written on a disk, which it takes for itself."),
          part->name, size);
      GtkWidget *label = gtk_label_new (text);

      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (label), 60);
      gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
      g_free (text);
      g_free (size);
    }
  else if (disk != NULL)
    {
      gchar *used = md_size_text (md_disk_used (disk));
      gchar *size = md_size_text (disk->size);
      gchar *about = g_strdup_printf (_("Free blocks and the space of no partition are left out: about %s to read."), used);
      gchar *whole = g_strdup_printf (_("The whole disk is read, %s, the free space too."), size);

      smart = choice (NULL, _("Only what is in use"), about);
      full = choice (smart, _("Every byte"), whole);
      gtk_box_pack_start (GTK_BOX (box), smart, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (box), full, FALSE, FALSE, 0);
      g_free (whole);
      g_free (about);
      g_free (size);
      g_free (used);
    }
  gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
  gtk_widget_show_all (box);

  if (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_OK)
    {
      MdJob *job = md_job_new (part != NULL ? MD_PARTITION_TO_IMAGE :
                                  disk != NULL ? MD_DISK_TO_IMAGE : MD_IMAGE_TO_IMAGE);
      gint   active = gtk_combo_box_get_active (GTK_COMBO_BOX (format));

      job->source = part != NULL ? g_strdup (part->name) :
                    disk != NULL ? g_strdup (disk->name) : NULL;
      job->image = g_strdup (image);
      job->dir = gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (folder));
      job->name = g_strdup (gtk_entry_get_text (GTK_ENTRY (name)));
      job->format = g_strdup (formats[MAX (active, 0)].format);
      job->full = full != NULL && gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (full));
      gtk_widget_destroy (dialog);
      if (job->dir == NULL || *job->name == '\0')
        {
          say (w, GTK_MESSAGE_INFO, _("A folder and a name are needed"), NULL);
          md_job_free (job);
        }
      else
        md_window_start (w->window, job);
    }
  else
    gtk_widget_destroy (dialog);
  g_free (suggested);
  g_free (stamp);
  g_date_time_unref (now);
}

/* Asks for an image that is there. NULL: none chosen. Free with g_free. */
static gchar *
choose_image (Window *w, const gchar *title)
{
  GtkFileChooserNative *chooser =
      gtk_file_chooser_native_new (title, GTK_WINDOW (w->window),
                                   GTK_FILE_CHOOSER_ACTION_OPEN, NULL, NULL);
  GtkFileFilter *images = gtk_file_filter_new (), *all = gtk_file_filter_new ();
  static const gchar *patterns[] = { "*.qcow2", "*.vhd", "*.vhdx", "*.vpc", "*.vmdk",
                                     "*.vdi", "*.raw", "*.img", "*.vtoy" };
  gchar *file = NULL;
  guint  i;

  gtk_file_filter_set_name (images, _("Images of disks"));
  for (i = 0; i < G_N_ELEMENTS (patterns); i++)
    gtk_file_filter_add_pattern (images, patterns[i]);
  gtk_file_filter_set_name (all, _("All files"));
  gtk_file_filter_add_pattern (all, "*");
  gtk_file_chooser_add_filter (GTK_FILE_CHOOSER (chooser), images);
  gtk_file_chooser_add_filter (GTK_FILE_CHOOSER (chooser), all);
  if (gtk_native_dialog_run (GTK_NATIVE_DIALOG (chooser)) == GTK_RESPONSE_ACCEPT)
    file = gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (chooser));
  g_object_unref (chooser);
  return file;
}

static void
on_to_image (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);
  MdDisk *disk = chosen_disk (w, _("Click on the disk to make an image of."));

  if (disk != NULL)
    new_image (w, disk, NULL, NULL);
}

static void
on_part_to_image (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window            *w = state_of (data);
  MdDisk            *disk;
  const MdPartition *p = chosen_partition (w, &disk);

  if (p == NULL)
    return;
  if (p->mount != NULL)
    {
      gchar *text = g_strdup_printf (_("%s is mounted on %s, and would change while it is copied. Unmount it first."),
                                     p->name, p->mount);

      say (w, GTK_MESSAGE_ERROR, _("That partition is in use"), text);
      g_free (text);
      return;
    }
  new_image (w, disk, p, NULL);
}

static void
on_from_image (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);
  MdDisk *disk = chosen_disk (w, _("Click on the disk to write the image on."));
  gchar  *image;

  if (disk == NULL)
    return;
  if (disk->system)
    {
      say (w, GTK_MESSAGE_ERROR, _("That disk cannot be written"),
           _("The running system is on it. Start from another system (a rescue stick) to write on this disk."));
      return;
    }
  image = choose_image (w, _("The image to write on the disk"));
  if (image != NULL)
    {
      MdJob *job = md_job_new (MD_IMAGE_TO_DISK);

      job->image = image;
      job->target = g_strdup (disk->name);
      md_window_start (w->window, job);
    }
}

static void
on_convert (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  Window *w = state_of (data);
  gchar  *image = choose_image (w, _("The image to make another of"));

  if (image != NULL)
    new_image (w, NULL, NULL, image);
  g_free (image);
}

/* ---- the window --------------------------------------------------------- */

static void
on_refresh (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  /* about to be made again: the disks are read then */
  if (state_of (data)->rebuild == 0)
    md_window_refresh (data);
}

static void
on_about (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gtk_show_about_dialog (GTK_WINDOW (data),
                         "program-name", "Manzolo Disks",
                         "version", APP_VERSION,
                         "comments", _("Disks drawn as they are: copy one on another, make an image of one, write an image back. The work is done by manzolo-disk-clone."),
                         "logo-icon-name", APP_ID,
                         "license-type", GTK_LICENSE_MIT_X11,
                         "website", "https://github.com/manzolo",
                         NULL);
}

static void
window_free (gpointer data)
{
  Window *w = data;

  g_clear_pointer (&w->disks, g_ptr_array_unref);
  g_free (w->selected);
  g_free (w->copied);
  g_free (w->copied_serial);
  g_free (w->copied_part);
  g_free (w->after);
  g_free (w->plan_source);
  g_free (w->plan_target);
  g_free (w->selected_serial);
  g_free (w->selected_part);
  /* who was still reading for this window is not answered any more */
  if (w->listing != NULL)
    md_run_free (w->listing);
  if (w->planning != NULL)
    md_run_free (w->planning);
  g_free (w);
}

/* Every action that reads the disks or opens a box goes through here: while
 * the disks are being read, or a work is going on, what is on the screen is
 * about to change, and a box opened now would speak of disks that are gone. */
static void
on_action (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  static const struct { const gchar *name; void (*run) (GSimpleAction *, GVariant *, gpointer); } all[] = {
    { "copy", on_copy }, { "copy-disk", on_copy_disk }, { "paste", on_paste },
    { "mount", on_mount }, { "unmount", on_unmount }, { "eject", on_eject },
    { "new-partition", on_new_partition }, { "delete-partition", on_delete_partition },
    { "edit-partition", on_edit_partition }, { "to-image", on_to_image },
    { "from-image", on_from_image }, { "convert", on_convert },
    { "part-to-image", on_part_to_image },
  };
  const gchar *name = g_action_get_name (G_ACTION (action));
  guint        i;

  if (md_window_is_busy (data))
    return;
  for (i = 0; i < G_N_ELEMENTS (all); i++)
    if (strcmp (all[i].name, name) == 0)
      all[i].run (action, parameter, data);
}

/* The window is not closed under a work that goes on as root: it would go on
 * with nobody to stop it or to say how it ended. */
static gboolean
on_close (GtkWidget *window, GdkEvent *event, gpointer data)
{
  Window *w = data;

  if (w->flow == NULL && w->chore == NULL)
    return FALSE;
  set_status (w, _("A work is going on: wait for its end, or stop it."));
  return TRUE;
}

/* An entry that takes no more than a filesystem can keep: these count bytes
 * (or, for the name in a GPT, units of UTF-16), not letters. */
static void
entry_limited (GtkEditable *entry, gpointer data)
{
  gint         limit = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (entry), "md-limit"));
  gboolean     utf16 = g_object_get_data (G_OBJECT (entry), "md-utf16") != NULL;
  const gchar *text = gtk_entry_get_text (GTK_ENTRY (entry));
  const gchar *p = text;
  gint         used = 0;

  if (limit <= 0)
    return;
  while (*p != '\0')
    {
      gunichar c = g_utf8_get_char (p);
      gint     cost = utf16 ? (c > 0xffff ? 2 : 1) : g_unichar_to_utf8 (c, NULL);

      if (used + cost > limit)
        {
          gchar *shorter = g_strndup (text, p - text);

          gtk_entry_set_text (GTK_ENTRY (entry), shorter);
          g_free (shorter);
          return;
        }
      used += cost;
      p = g_utf8_next_char (p);
    }
}

static void
entry_limit (GtkWidget *entry, gint limit, gboolean utf16)
{
  gtk_entry_set_max_length (GTK_ENTRY (entry), limit);
  g_object_set_data (G_OBJECT (entry), "md-limit", GINT_TO_POINTER (limit));
  g_object_set_data (G_OBJECT (entry), "md-utf16", utf16 ? entry : NULL);
  if (g_object_get_data (G_OBJECT (entry), "md-limited") == NULL)
    {
      g_object_set_data (G_OBJECT (entry), "md-limited", entry);
      g_signal_connect (entry, "changed", G_CALLBACK (entry_limited), NULL);
    }
  entry_limited (GTK_EDITABLE (entry), NULL);
}

/* A button of the bar at the top: a small picture and a word. */
static GtkWidget *
bar_button (const gchar *icon, const gchar *label, const gchar *tip, const gchar *action)
{
  GtkWidget *button = gtk_button_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

  gtk_box_pack_start (GTK_BOX (box), gtk_image_new_from_icon_name (icon, GTK_ICON_SIZE_BUTTON),
                      FALSE, FALSE, 0);
  if (label != NULL)
    gtk_box_pack_start (GTK_BOX (box), gtk_label_new (label), FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (button), box);
  gtk_widget_set_tooltip_text (button, tip);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
  return button;
}

/* A button of the bar that opens a menu; the model becomes of the button. */
static GtkWidget *
bar_menu (const gchar *name, const gchar *icon, const gchar *label, const gchar *tip,
          GMenu *model)
{
  GtkWidget *button = gtk_menu_button_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

  gtk_box_pack_start (GTK_BOX (box), gtk_image_new_from_icon_name (icon, GTK_ICON_SIZE_BUTTON),
                      FALSE, FALSE, 0);
  if (label != NULL)
    {
      gtk_box_pack_start (GTK_BOX (box), gtk_label_new (label), FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (box),
                          gtk_image_new_from_icon_name ("pan-down-symbolic", GTK_ICON_SIZE_BUTTON),
                          FALSE, FALSE, 0);
    }
  gtk_container_add (GTK_CONTAINER (button), box);
  gtk_widget_set_tooltip_text (button, tip);
  gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (button), G_MENU_MODEL (model));
  gtk_menu_button_set_use_popover (GTK_MENU_BUTTON (button), TRUE);
  g_object_unref (model);
  gtk_widget_set_name (button, name);
  return button;
}

static GtkWidget *
legend (void)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  guint      i;

  for (i = 0; md_types_with_colour[i] != NULL; i++)
    {
      GtkWidget *label = gtk_label_new (NULL);
      GdkRGBA    colour;
      gchar     *markup;

      md_type_colour (md_types_with_colour[i], &colour);
      markup = g_markup_printf_escaped (
          "<span foreground=\"#%02x%02x%02x\">■</span> <small>%s</small>",
          (guint) (colour.red * 255), (guint) (colour.green * 255),
          (guint) (colour.blue * 255),
          strcmp (md_types_with_colour[i], "crypto_LUKS") == 0 ? "LUKS"
          : strcmp (md_types_with_colour[i], "LVM2_member") == 0 ? "LVM"
          : strcmp (md_types_with_colour[i], "vfat") == 0 ? "FAT"
          : md_types_with_colour[i]);
      gtk_label_set_markup (GTK_LABEL (label), markup);
      g_free (markup);
      gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
    }
  return box;
}

/* Everything in the window that has words in it: made again when the
 * language changes. */
static void
build (Window *w)
{
  GtkWidget *header = w->header;
  GtkWidget *box, *scrolled, *bottom, *reading, *spinner, *label;

  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_container_add (GTK_CONTAINER (w->window), box);

  /* The bar at the top is the title of the window: what is done most as
   * buttons, the rest in three menus by what it is about. */
  {
    GtkWidget *pair = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    GMenu     *menu, *section;

    gtk_style_context_add_class (gtk_widget_get_style_context (pair), "linked");
    gtk_box_pack_start (GTK_BOX (pair),
                        bar_button ("edit-copy-symbolic", _("Copy"),
                                    _("Copy the disk or the partition that is chosen (Ctrl+C)"),
                                    "win.copy"), FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (pair),
                        bar_button ("edit-paste-symbolic", _("Paste"),
                                    _("Put what was copied on the disk that is chosen (Ctrl+V)"),
                                    "win.paste"), FALSE, FALSE, 0);
    w->forget = bar_button ("edit-clear-symbolic", _("Cancel copy"),
                            _("Forget what was copied: nothing was written yet (Esc)"),
                            "win.forget");
    gtk_widget_set_name (w->forget, "md-forget");
    gtk_widget_set_no_show_all (w->forget, TRUE);
    gtk_widget_show_all (gtk_bin_get_child (GTK_BIN (w->forget)));
    gtk_box_pack_start (GTK_BOX (pair), w->forget, FALSE, FALSE, 0);
    gtk_header_bar_pack_start (GTK_HEADER_BAR (header), pair);

    menu = g_menu_new ();
    section = g_menu_new ();
    g_menu_append (section, _("New, in the free space…"), "win.new-partition");
    g_menu_append (section, _("Change label and name…"), "win.edit-partition");
    g_menu_append (section, _("Delete…"), "win.delete-partition");
    g_menu_append (section, _("Make an image of it…"), "win.part-to-image");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("Mount"), "win.mount");
    g_menu_append (section, _("Unmount"), "win.unmount");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("Information"), "win.information");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    gtk_header_bar_pack_start (GTK_HEADER_BAR (header),
                               bar_menu ("md-menu-partition", "drive-harddisk-symbolic", _("Partition"),
                                         _("What can be done with the partition, or the free space, that is chosen"),
                                         menu));

    menu = g_menu_new ();
    section = g_menu_new ();
    g_menu_append (section, _("Copy the whole disk"), "win.copy-disk");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("Make an image of it…"), "win.to-image");
    g_menu_append (section, _("Write an image on it…"), "win.from-image");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("Unmount and disconnect"), "win.eject");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("Information"), "win.information-disk");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    gtk_header_bar_pack_start (GTK_HEADER_BAR (header),
                               bar_menu ("md-menu-disk", "drive-multidisk-symbolic", _("Disk"),
                                         _("What can be done with the disk that is chosen"),
                                         menu));


    menu = g_menu_new ();
    g_menu_append (menu, _("Image to image…"), "win.convert");
    section = g_menu_new ();
    g_menu_append (section, "English", "win.language::en");
    g_menu_append (section, "Italiano", "win.language::it");
    g_menu_append_section (menu, _("Language"), G_MENU_MODEL (section));
    g_object_unref (section);
    section = g_menu_new ();
    g_menu_append (section, _("About"), "win.about");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    g_object_unref (section);
    gtk_header_bar_pack_end (GTK_HEADER_BAR (header),
                             bar_menu ("md-menu-more", "open-menu-symbolic", NULL, _("More"), menu));
    gtk_header_bar_pack_end (GTK_HEADER_BAR (header),
                             bar_button ("view-refresh-symbolic", NULL,
                                         _("Read the disks again (F5)"), "win.refresh"));
    /* at the right, beside the reading: only the sign, as on a player */
    w->eject = bar_button ("media-eject-symbolic", NULL,
                           _("Eject: unmount the disk that is chosen and disconnect it, then it can be unplugged"),
                           "win.eject");
    gtk_widget_set_name (w->eject, "md-eject");
    atk_object_set_name (gtk_widget_get_accessible (w->eject), _("Eject"));
    gtk_widget_set_no_show_all (w->eject, TRUE);
    gtk_widget_show_all (gtk_bin_get_child (GTK_BIN (w->eject)));
    gtk_header_bar_pack_end (GTK_HEADER_BAR (header), w->eject);
  }

  w->stack = gtk_stack_new ();
  gtk_box_pack_start (GTK_BOX (box), w->stack, TRUE, TRUE, 0);

  scrolled = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  w->list = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_container_set_border_width (GTK_CONTAINER (w->list), 10);
  gtk_container_add (GTK_CONTAINER (scrolled), w->list);
  gtk_stack_add_named (GTK_STACK (w->stack), scrolled, "disks");

  reading = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_set_valign (reading, GTK_ALIGN_CENTER);
  spinner = gtk_spinner_new ();
  gtk_spinner_start (GTK_SPINNER (spinner));
  gtk_widget_set_size_request (spinner, 32, 32);
  gtk_box_pack_start (GTK_BOX (reading), spinner, FALSE, FALSE, 0);
  w->reading_label = gtk_label_new (_("Reading the disks…"));
  gtk_box_pack_start (GTK_BOX (reading), w->reading_label, FALSE, FALSE, 0);
  gtk_stack_add_named (GTK_STACK (w->stack), reading, "reading");

  w->nothing_label = gtk_label_new (NULL);
  gtk_label_set_justify (GTK_LABEL (w->nothing_label), GTK_JUSTIFY_CENTER);
  gtk_label_set_selectable (GTK_LABEL (w->nothing_label), TRUE);
  gtk_stack_add_named (GTK_STACK (w->stack), w->nothing_label, "nothing");

  bottom = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_container_set_border_width (GTK_CONTAINER (bottom), 8);
  w->status = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (w->status), 0);
  gtk_label_set_ellipsize (GTK_LABEL (w->status), PANGO_ELLIPSIZE_END);
  gtk_widget_set_name (w->status, "md-status");
  gtk_box_pack_start (GTK_BOX (bottom), w->status, TRUE, TRUE, 0);
  label = legend ();
  gtk_box_pack_end (GTK_BOX (bottom), label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), bottom, FALSE, FALSE, 0);

  gtk_widget_show_all (box);
  gtk_widget_show_all (header);
}

static void
destroy_one (GtkWidget *widget, gpointer data)
{
  gtk_widget_destroy (widget);
}

/* A menu of the bar that is open, or that is still fading away, has the mouse
 * for itself. Destroyed as it is it would keep it, and no click would reach
 * the window any more: it is closed first, at once. */
static void
close_menu (GtkWidget *widget, gpointer data)
{
  if (GTK_IS_MENU_BUTTON (widget))
    {
      GtkPopover *menu = gtk_menu_button_get_popover (GTK_MENU_BUTTON (widget));

      if (menu != NULL)
        gtk_widget_hide (GTK_WIDGET (menu));
    }
}

static gboolean
build_again (gpointer data)
{
  Window    *w = data;
  GtkWidget *old;

  /* Nothing was started meanwhile: while this waits the window is busy. If
   * the window is closed, this is called off (on_destroy). */
  w->rebuild = 0;
  gtk_container_foreach (GTK_CONTAINER (w->header), close_menu, NULL);
  close_view_menu (w);
  if ((old = gtk_bin_get_child (GTK_BIN (w->window))) != NULL)
    gtk_widget_destroy (old);
  gtk_container_foreach (GTK_CONTAINER (w->header), destroy_one, NULL);
  build (w);
  md_window_refresh (w->window);
  return G_SOURCE_REMOVE;
}

static void
on_destroy (GtkWidget *window, gpointer data)
{
  Window *w = data;

  close_view_menu (w);
  if (w->rebuild != 0)
    g_source_remove (w->rebuild);
  w->rebuild = 0;
}

static void
fold_menu (GtkWidget *widget, gpointer data)
{
  if (GTK_IS_MENU_BUTTON (widget) && gtk_menu_button_get_popover (GTK_MENU_BUTTON (widget)) != NULL)
    gtk_popover_popdown (gtk_menu_button_get_popover (GTK_MENU_BUTTON (widget)));
}

static void
on_language (GSimpleAction *action, GVariant *value, gpointer data)
{
  Window      *w = state_of (data);
  const gchar *language = g_variant_get_string (value, NULL);

  gboolean     same = strcmp (language, md_language_get ()) == 0, kept;

  /* a choice among some leaves the menu open, by itself */
  gtk_container_foreach (GTK_CONTAINER (w->header), fold_menu, NULL);
  if (w->flow != NULL || w->chore != NULL || w->planning != NULL || w->rebuild != 0)
    return;
  /* the one it speaks already is written down too: it may speak it only
   * because it was told so at its start */
  kept = md_settings_keep_language (language);
  if (same)
    {
      if (!kept)
        set_status (w, _("The language could not be written in the settings: it is for this time only."));
      return;
    }
  /* the disks are being read: they are read again after, in the new language */
  if (w->listing != NULL)
    md_run_free (w->listing);
  w->listing = NULL;
  md_language_set (language);
  g_simple_action_set_state (action, value);
  if (!kept)
    {
      g_free (w->after);
      w->after = g_strdup (_("The language could not be written in the settings: it is for this time only."));
    }
  /* not now: the menu this was chosen from is one of the things made again */
  w->rebuild = g_idle_add (build_again, w);
}

/* Esc calls a copy off, unless a menu is open: it closes that. */
static gboolean
on_key (GtkWidget *window, GdkEventKey *event, gpointer data)
{
  GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));
  GAction   *forget = g_action_map_lookup_action (G_ACTION_MAP (window), "forget");

  if (event->keyval != GDK_KEY_Escape || !g_action_get_enabled (forget) ||
      (focus != NULL && gtk_widget_get_ancestor (focus, GTK_TYPE_POPOVER) != NULL))
    return FALSE;
  g_action_activate (forget, NULL);
  return TRUE;
}

GtkWidget *
md_window_new (GtkApplication *app)
{
  static const GActionEntry actions[] = {
    { "refresh", on_refresh }, { "copy", on_action }, { "copy-disk", on_action },
    { "paste", on_action }, { "mount", on_action }, { "unmount", on_action },
    { "eject", on_action }, { "new-partition", on_action },
    { "delete-partition", on_action },
    { "edit-partition", on_action },
    { "to-image", on_action }, { "from-image", on_action },
    { "convert", on_action }, { "about", on_about },
    { "information", on_information }, { "information-disk", on_information },
    /* a copy is called off while the disks are read, too */
    { "forget", on_forget }, { "part-to-image", on_action },
  };
  static const struct { const gchar *action; const gchar *accels[3]; } keys[] = {
    { "win.refresh", { "F5", "<Primary>r", NULL } },
    { "win.copy", { "<Primary>c", NULL } },
    { "win.paste", { "<Primary>v", NULL } },
    { "win.to-image", { "<Primary>s", NULL } },
    { "win.from-image", { "<Primary>o", NULL } },
  };
  Window     *w = g_new0 (Window, 1);
  guint       i;

  w->window = gtk_application_window_new (app);
  w->selected_at = -1;
  g_object_set_data_full (G_OBJECT (w->window), "md-window", w, window_free);
  g_signal_connect (w->window, "delete-event", G_CALLBACK (on_close), w);
  gtk_window_set_title (GTK_WINDOW (w->window), "Manzolo Disks");
  gtk_window_set_icon_name (GTK_WINDOW (w->window), APP_ID);
  gtk_window_set_default_size (GTK_WINDOW (w->window), 980, 640);
  g_action_map_add_action_entries (G_ACTION_MAP (w->window), actions,
                                   G_N_ELEMENTS (actions), w->window);
  for (i = 0; i < G_N_ELEMENTS (keys); i++)
    gtk_application_set_accels_for_action (app, keys[i].action, keys[i].accels);

  {
    GSimpleAction *language = g_simple_action_new_stateful (
        "language", G_VARIANT_TYPE_STRING, g_variant_new_string (md_language_get ()));

    g_signal_connect (language, "activate", G_CALLBACK (on_language), w->window);
    g_action_map_add_action (G_ACTION_MAP (w->window), G_ACTION (language));
    g_object_unref (language);
  }
  g_signal_connect (w->window, "key-press-event", G_CALLBACK (on_key), w);
  g_signal_connect (w->window, "destroy", G_CALLBACK (on_destroy), w);
  w->header = gtk_header_bar_new ();
  gtk_header_bar_set_show_close_button (GTK_HEADER_BAR (w->header), TRUE);
  gtk_header_bar_set_title (GTK_HEADER_BAR (w->header), "Manzolo Disks");
  gtk_window_set_titlebar (GTK_WINDOW (w->window), w->header);
  build (w);
  md_window_refresh (w->window);
  return w->window;
}
