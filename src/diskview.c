/* diskview.c - see diskview.h. */
#include "diskview.h"

#include <math.h>
#include <string.h>

#include "i18n.h"

#define VIEW_HEIGHT   124
#define PAD            14
#define BAR_TOP        54
#define BAR_HEIGHT     42
#define SEGMENT_MIN    44.0
#define SEGMENT_GAP     2.0

typedef struct {
  const MdDisk *disk;
  GArray       *segments;      /* of MdSegment */
  GArray       *edges;         /* of gdouble: where each begins, and the end */
  gboolean      selected, copied, note_warning;
  gchar        *note;
  gint64        piece;         /* where the chosen piece begins, or -1 */
  gchar        *copied_partition;
  gdouble       scale;         /* its size against the largest disk shown, 0: not told */
} View;

static const struct { const gchar *type; const gchar *colour; } colours[] = {
  { "ext4", "#4d7a5c" }, { "ext3", "#4d7a5c" }, { "ext2", "#4d7a5c" },
  { "ntfs", "#2f8fb8" }, { "vfat", "#d98200" }, { "exfat", "#d9730d" },
  { "btrfs", "#5b62c9" }, { "xfs", "#ab5070" }, { "swap", "#b0573a" },
  { "crypto_LUKS", "#5a6b7b" }, { "LVM2_member", "#8c6a24" },
};
const gchar * const md_types_with_colour[] = {
  "ext4", "ntfs", "vfat", "btrfs", "xfs", "swap", "crypto_LUKS", "LVM2_member",
  NULL
};

void
md_type_colour (const gchar *type, GdkRGBA *colour)
{
  guint i;

  for (i = 0; type != NULL && i < G_N_ELEMENTS (colours); i++)
    if (strcmp (colours[i].type, type) == 0)
      {
        gdk_rgba_parse (colour, colours[i].colour);
        return;
      }
  gdk_rgba_parse (colour, "#888888");
}

static View *
view_of (GtkWidget *widget)
{
  return g_object_get_data (G_OBJECT (widget), "md-view");
}

static void
view_free (gpointer data)
{
  View *view = data;

  g_array_unref (view->segments);
  g_array_unref (view->edges);
  g_free (view->note);
  g_free (view->copied_partition);
  g_free (view);
}

/* Where the pieces begin, for a bar `width` wide: in proportion, but none
 * so thin that it cannot be seen or pointed at. */
static void
lay_out (View *view, gdouble width)
{
  guint    n = view->segments->len, i;
  gdouble *w = g_new0 (gdouble, n + 1);
  gdouble  total = 0, over = 0, spare = 0, x = PAD;

  g_array_set_size (view->edges, 0);
  for (i = 0; i < n; i++)
    total += (gdouble) g_array_index (view->segments, MdSegment, i).size;
  for (i = 0; i < n; i++)
    {
      gdouble share = total > 0
          ? (gdouble) g_array_index (view->segments, MdSegment, i).size / total
          : 1.0 / n;

      w[i] = MAX (SEGMENT_MIN, share * width);
      over += w[i];
      spare += w[i] - SEGMENT_MIN;
    }
  /* What the thin ones took comes from the wide ones, each for its part. */
  if (over > width && spare > 0)
    {
      gdouble take = MIN (1.0, (over - width) / spare);

      for (i = 0; i < n; i++)
        w[i] -= (w[i] - SEGMENT_MIN) * take;
    }
  for (i = 0; i < n; i++)
    {
      g_array_append_val (view->edges, x);
      x += w[i];
    }
  g_array_append_val (view->edges, x);
  g_free (w);
}

/* The corners of everything drawn here: rectangles, their corners just
 * taken off. */
#define RADIUS 3.0
#define GAUGE_WIDTH 120.0

static void
rounded (cairo_t *cr, gdouble x, gdouble y, gdouble w, gdouble h, gdouble r)
{
  r = MIN (r, MIN (w, h) / 2);
  cairo_new_sub_path (cr);
  cairo_arc (cr, x + w - r, y + r, r, -G_PI / 2, 0);
  cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI / 2);
  cairo_arc (cr, x + r, y + h - r, r, G_PI / 2, G_PI);
  cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
  cairo_close_path (cr);
}

/* Text at (x, y), cut with "…" at `width`; returns how wide it came. */
static gint
text_at (GtkWidget *widget, cairo_t *cr, const gchar *text, gdouble x,
         gdouble y, gdouble width, const GdkRGBA *colour, gboolean bold,
         gdouble scale)
{
  PangoLayout    *layout = gtk_widget_create_pango_layout (widget, text);
  PangoAttrList  *attrs = pango_attr_list_new ();
  gint            w;

  if (bold)
    pango_attr_list_insert (attrs, pango_attr_weight_new (PANGO_WEIGHT_BOLD));
  pango_attr_list_insert (attrs, pango_attr_scale_new (scale));
  pango_layout_set_attributes (layout, attrs);
  pango_attr_list_unref (attrs);
  if (width > 0)
    {
      pango_layout_set_width (layout, (gint) (width * PANGO_SCALE));
      pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);
    }
  gdk_cairo_set_source_rgba (cr, colour);
  cairo_move_to (cr, x, y);
  pango_cairo_show_layout (cr, layout);
  pango_layout_get_pixel_size (layout, &w, NULL);
  g_object_unref (layout);
  return w;
}

/* A small label with a coloured back, its right edge at `right`; returns
 * where it begins. */
static gdouble
badge (GtkWidget *widget, cairo_t *cr, const gchar *text, gdouble right,
       gdouble y, const gchar *colour)
{
  PangoLayout *layout = gtk_widget_create_pango_layout (widget, text);
  PangoAttrList *attrs = pango_attr_list_new ();
  GdkRGBA      back, white = { 1, 1, 1, 1 };
  gint         w, h;

  pango_attr_list_insert (attrs, pango_attr_scale_new (0.8));
  pango_attr_list_insert (attrs, pango_attr_weight_new (PANGO_WEIGHT_BOLD));
  pango_layout_set_attributes (layout, attrs);
  pango_attr_list_unref (attrs);
  pango_layout_get_pixel_size (layout, &w, &h);
  gdk_rgba_parse (&back, colour);
  gdk_cairo_set_source_rgba (cr, &back);
  rounded (cr, right - w - 16, y, w + 16, h + 6, RADIUS);
  cairo_fill (cr);
  gdk_cairo_set_source_rgba (cr, &white);
  cairo_move_to (cr, right - w - 8, y + 3);
  pango_cairo_show_layout (cr, layout);
  g_object_unref (layout);
  return right - w - 16;
}

static gchar *
description (const MdDisk *disk)
{
  GString *text = g_string_new (disk->name);

  if (disk->bus != NULL)
    {
      gchar *bus = g_ascii_strup (disk->bus, -1);

      g_string_append_printf (text, "  ·  %s", bus);
      g_free (bus);
    }
  g_string_append_printf (text, "  ·  %s",
                          disk->removable ? _("removable")
                                          : disk->rotates ? _("hard disk") : _("SSD"));
  if (disk->table != NULL)
    g_string_append_printf (text, "  ·  %s",
                            strcmp (disk->table, "dos") == 0 ? "MBR" : "GPT");
  else
    g_string_append_printf (text, "  ·  %s", _("no partition table"));
  if (disk->serial != NULL)
    g_string_append_printf (text, "  ·  %s", disk->serial);
  return g_string_free (text, FALSE);
}

/* What a partition holds, in a word: its filesystem; where there is none,
 * what its kind says it is (MSR, BIOS boot, extended); where the kind is one
 * that should hold files, that no filesystem was found. `brief`: for a
 * partition drawn thin. */
static const gchar *
what (const MdPartition *partition, gboolean brief)
{
  const gchar *role;

  if (partition->type != NULL)
    return partition->type;
  role = md_partition_role (partition, NULL);
  if (role != NULL)
    return role;
  return brief ? "—" : _("no filesystem");
}

static gboolean
draw (GtkWidget *widget, cairo_t *cr, gpointer user_data)
{
  View            *view = view_of (widget);
  const MdDisk    *disk = view->disk;
  GtkStyleContext *style = gtk_widget_get_style_context (widget);
  gint             width = gtk_widget_get_allocated_width (widget);
  gint             height = gtk_widget_get_allocated_height (widget);
  GdkRGBA          fg, dim, card, accent, white = { 1, 1, 1, 1 };
  gchar           *size = md_size_text (disk->size), *text;
  gdouble          right = width - PAD - 6;
  guint            i;

  gtk_style_context_get_color (style, gtk_widget_get_state_flags (widget), &fg);
  dim = fg;
  dim.alpha = 0.62;
  if (!gtk_style_context_lookup_color (style, "theme_base_color", &card))
    gdk_rgba_parse (&card, "#ffffff");
  if (!gtk_style_context_lookup_color (style, "theme_selected_bg_color", &accent))
    gdk_rgba_parse (&accent, "#5b62c9");

  /* The card, with a border that says which one is chosen. */
  rounded (cr, 4.5, 4.5, width - 9, height - 9, RADIUS + 1);
  gdk_cairo_set_source_rgba (cr, &card);
  cairo_fill_preserve (cr);
  if (view->selected)
    {
      gdk_cairo_set_source_rgba (cr, &accent);
      cairo_set_line_width (cr, 2.5);
    }
  else
    {
      cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.16);
      cairo_set_line_width (cr, 1);
    }
  cairo_stroke (cr);

  if (disk->system)
    right = badge (widget, cr, _("SYSTEM"), right, 13, "#c62828") - 6;
  if (view->copied)
    right = badge (widget, cr, _("COPIED"), right, 13, "#5b62c9") - 6;

  text = g_strdup_printf ("%s  —  %s", md_disk_title (disk), size);
  text_at (widget, cr, text, PAD + 4, 11, right - PAD - 10, &fg, TRUE, 1.08);
  g_free (text);
  if (view->scale > 0)
    {
      /* how large it is beside the largest one: the bars are all as long */
      gdouble gx = width - PAD - 6 - GAUGE_WIDTH, gy = 38.5;

      rounded (cr, gx, gy, GAUGE_WIDTH, 5, 2.5);
      cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.14);
      cairo_fill (cr);
      rounded (cr, gx, gy, MAX (5.0, GAUGE_WIDTH * MIN (view->scale, 1.0)), 5, 2.5);
      cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.55);
      cairo_fill (cr);
    }
  text = description (disk);
  text_at (widget, cr, text, PAD + 4, 32,
           width - 2 * PAD - 8 - (view->scale > 0 ? GAUGE_WIDTH + 12 : 0), &dim, FALSE, 0.86);
  g_free (text);
  g_free (size);

  lay_out (view, width - 2 * PAD);
  for (i = 0; i < view->segments->len; i++)
    {
      const MdSegment *s = &g_array_index (view->segments, MdSegment, i);
      gdouble x = g_array_index (view->edges, gdouble, i);
      gdouble w = g_array_index (view->edges, gdouble, i + 1) - x - SEGMENT_GAP;
      GdkRGBA colour;

      if (s->partition == NULL)
        {
          /* Space of no partition: an empty box with a dashed edge. */
          const double dash[] = { 4, 3 };

          rounded (cr, x + 0.5, BAR_TOP + 0.5, w - 1, BAR_HEIGHT - 1, RADIUS);
          cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.05);
          cairo_fill_preserve (cr);
          cairo_set_dash (cr, dash, 2, 0);
          cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.35);
          cairo_set_line_width (cr, 1);
          cairo_stroke (cr);
          cairo_set_dash (cr, NULL, 0, 0);
          if (w > 70)
            {
              gchar *free_size = md_size_text (s->size);

              text = g_strdup_printf ("%s %s", free_size, _("free"));
              text_at (widget, cr, text, x + 8, BAR_TOP + 13, w - 12, &dim,
                       FALSE, 0.84);
              g_free (text);
              g_free (free_size);
            }
          continue;
        }

      md_type_colour (s->partition->type, &colour);
      /* The whole partition pale, what is in use in it full. */
      rounded (cr, x, BAR_TOP, w, BAR_HEIGHT, RADIUS);
      cairo_set_source_rgba (cr, colour.red, colour.green, colour.blue, 0.38);
      cairo_fill (cr);
      if (s->partition->used != 0 && s->size > 0)
        {
          gdouble part = s->partition->used < 0
              ? 1.0 : (gdouble) s->partition->used / (gdouble) s->size;

          cairo_save (cr);
          rounded (cr, x, BAR_TOP, w, BAR_HEIGHT, RADIUS);
          cairo_clip (cr);
          cairo_rectangle (cr, x, BAR_TOP, MAX (3.0, w * part), BAR_HEIGHT);
          gdk_cairo_set_source_rgba (cr, &colour);
          cairo_fill (cr);
          cairo_restore (cr);
        }
      if (w > 40)
        {
          const gchar *name = strrchr (s->partition->name, '/');
          gchar       *part_size = md_size_text (s->size);

          /* A thin one has room for its number only. */
          if (w < 84)
            text = g_strdup_printf ("%d", s->partition->number);
          else
            text = s->partition->label != NULL
                ? g_strdup_printf ("%s  %s", name != NULL ? name + 1 : "",
                                   s->partition->label)
                : g_strdup (name != NULL ? name + 1 : "");
          cairo_save (cr);
          cairo_rectangle (cr, x, BAR_TOP, w, BAR_HEIGHT);
          cairo_clip (cr);
          /* A shadow under the words: they stand on two tints. */
          text_at (widget, cr, text, x + 8, BAR_TOP + 5, w - 12,
                   &(GdkRGBA) { 0, 0, 0, 0.35 }, TRUE, 0.86);
          text_at (widget, cr, text, x + 7, BAR_TOP + 4, w - 12, &white, TRUE, 0.86);
          g_free (text);
          if (w < 84)
            text = g_strdup (what (s->partition, TRUE));
          else
            text = g_strdup_printf ("%s · %s", what (s->partition, FALSE), part_size);
          text_at (widget, cr, text, x + 8, BAR_TOP + 23, w - 12,
                   &(GdkRGBA) { 0, 0, 0, 0.35 }, FALSE, 0.8);
          text_at (widget, cr, text, x + 7, BAR_TOP + 22, w - 12, &white, FALSE, 0.8);
          cairo_restore (cr);
          g_free (text);
          g_free (part_size);
        }
    }
  /* Over the pieces: a ring around the one that is chosen, a dashed one
   * around the partition that was copied. */
  for (i = 0; i < view->segments->len; i++)
    {
      const MdSegment *s = &g_array_index (view->segments, MdSegment, i);
      gdouble x = g_array_index (view->edges, gdouble, i);
      gdouble w = g_array_index (view->edges, gdouble, i + 1) - x - SEGMENT_GAP;

      if (s->partition != NULL && view->copied_partition != NULL &&
          strcmp (s->partition->name, view->copied_partition) == 0)
        {
          const double dash[] = { 6, 4 };

          rounded (cr, x + 2.5, BAR_TOP + 2.5, w - 5, BAR_HEIGHT - 5, RADIUS - 1);
          cairo_set_dash (cr, dash, 2, 0);
          gdk_cairo_set_source_rgba (cr, &white);
          cairo_set_line_width (cr, 2);
          cairo_stroke (cr);
          cairo_set_dash (cr, NULL, 0, 0);
        }
      if (view->piece >= 0 && (guint64) view->piece == s->start)
        {
          rounded (cr, x - 1.5, BAR_TOP - 3.5, w + 3, BAR_HEIGHT + 7, RADIUS + 1);
          gdk_cairo_set_source_rgba (cr, &accent);
          cairo_set_line_width (cr, 2.5);
          cairo_stroke (cr);
        }
    }
  if (view->segments->len == 0)
    text_at (widget, cr, _("Nothing on this disk"), PAD + 8, BAR_TOP + 12,
             width - 2 * PAD, &dim, FALSE, 0.9);

  if (view->note != NULL)
    {
      GdkRGBA warn;

      gdk_rgba_parse (&warn, "#c62828");
      text_at (widget, cr, view->note, PAD + 4, BAR_TOP + BAR_HEIGHT + 6,
                      width - 2 * PAD - 8, view->note_warning ? &warn : &dim,
               view->note_warning, 0.84);
    }
  return FALSE;
}

const MdSegment *
md_disk_view_segment_at (GtkWidget *widget, gdouble x, gdouble y)
{
  View *view = view_of (widget);
  guint i;

  if (y < BAR_TOP || y > BAR_TOP + BAR_HEIGHT)
    return NULL;
  lay_out (view, gtk_widget_get_allocated_width (widget) - 2 * PAD);
  for (i = 0; i < view->segments->len; i++)
    if (x >= g_array_index (view->edges, gdouble, i) &&
        x < g_array_index (view->edges, gdouble, i + 1))
      return &g_array_index (view->segments, MdSegment, i);
  return NULL;
}

const MdPartition *
md_disk_view_partition_at (GtkWidget *widget, gdouble x, gdouble y)
{
  const MdSegment *segment = md_disk_view_segment_at (widget, x, y);

  return segment != NULL ? segment->partition : NULL;
}

/* A line of a tooltip: "what: value". */
static void
line (GString *text, const gchar *name, const gchar *value)
{
  if (value != NULL && *value != '\0')
    g_string_append_printf (text, "\n%s: %s", name, value);
}

/* Where a partition begins, as a person says it: "1 MiB", "20.5 GiB". */
static gchar *
offset_text (guint64 bytes)
{
  if (bytes >= ((guint64) 1 << 30))
    return g_strdup_printf ("%.4g GiB", (gdouble) bytes / (gdouble) ((guint64) 1 << 30));
  return g_strdup_printf ("%.4g MiB", (gdouble) bytes / (gdouble) (1 << 20));
}

gchar *
md_disk_view_about_disk (const MdDisk *disk)
{
  GString *text = g_string_new (NULL);
  gchar   *size = md_size_text (disk->size), *value;
  guint64  parts = 0;
  guint    i;

  g_string_append_printf (text, "%s  —  %s", md_disk_title (disk), size);
  g_free (size);
  line (text, _("Device"), disk->name);
  value = disk->bus != NULL ? g_ascii_strup (disk->bus, -1) : NULL;
  line (text, _("Connection"), value);
  g_free (value);
  line (text, _("Kind"), disk->removable ? _("removable")
                                           : disk->rotates ? _("hard disk") : _("SSD"));
  line (text, _("Partition table"),
        disk->table == NULL ? _("none")
        : strcmp (disk->table, "dos") == 0 ? "MBR (dos)" : "GPT");
  value = g_strdup_printf ("%" G_GUINT64_FORMAT " bytes", disk->size);
  line (text, _("Exact size"), value);
  g_free (value);
  if (disk->sector > 0)
    {
      value = g_strdup_printf ("%u bytes", disk->sector);
      line (text, _("Sector"), value);
      g_free (value);
    }
  line (text, _("Serial number"), disk->serial);
  value = g_strdup_printf ("%u", disk->partitions->len);
  line (text, _("Partitions"), value);
  g_free (value);
  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);

      /* in an MBR the logical ones are inside the extended one, which counts */
      if (disk->table == NULL || strcmp (disk->table, "dos") != 0 || p->number <= 4)
        parts += p->size;
    }
  if (disk->size > parts)
    {
      value = md_size_text (disk->size - parts);
      line (text, _("Not in a partition"), value);
      g_free (value);
    }
  value = md_size_text (md_disk_used (disk));
  line (text, _("In use"), value);
  g_free (value);
  if (disk->system)
    g_string_append_printf (text, "\n\n%s", _("The running system is on this disk: it is never written."));
  return g_string_free (text, FALSE);
}

gchar *
md_disk_view_about_partition (const MdDisk *disk, const MdPartition *p)
{
  GString     *text = g_string_new (p->name);
  const gchar *about = NULL;
  gchar       *value;

  md_partition_role (p, &about);
  g_string_append_printf (text, "  —  %s", what (p, FALSE));
  if (p->label != NULL)
    g_string_append_printf (text, "  “%s”", p->label);
  line (text, _("Type in the table"), p->kind);
  line (text, _("Name in the table"), p->part_name);
  value = md_size_text (p->size);
  if (p->used >= 0)
    {
      gchar *used = md_size_text ((guint64) p->used);
      gchar *left = md_size_text (p->size > (guint64) p->used ? p->size - (guint64) p->used : 0);
      gchar *all = g_strdup_printf (_("%s, %s in use (%d%%), %s free"), value, used,
                                    p->size > 0 ? (gint) round (100.0 * p->used / p->size) : 0,
                                    left);

      line (text, _("Size"), all);
      g_free (all);
      g_free (left);
      g_free (used);
    }
  else
    line (text, _("Size"), value);
  g_free (value);
  value = g_strdup_printf ("%" G_GUINT64_FORMAT " bytes", p->size);
  line (text, _("Exact size"), value);
  g_free (value);
  value = offset_text (p->start);
  line (text, _("Begins at"), value);
  g_free (value);
  if (p->number > 0)
    {
      value = disk != NULL && disk->table != NULL && strcmp (disk->table, "dos") == 0 && p->number > 4
          ? g_strdup_printf (_("%d (logical)"), p->number) : g_strdup_printf ("%d", p->number);
      line (text, _("Number"), value);
      g_free (value);
    }
  line (text, _("Mounted on"), p->mount);
  if (about != NULL && p->type == NULL)
    g_string_append_printf (text, "\n\n%s", _(about));
  else if (p->type != NULL && p->kind != NULL && g_str_has_prefix (p->kind, "Microsoft") &&
           (g_str_has_prefix (p->type, "ext") || strcmp (p->type, "xfs") == 0 ||
            strcmp (p->type, "btrfs") == 0 || strcmp (p->type, "swap") == 0))
    /* the table says one thing and the partition holds another: who reads
     * "Microsoft" on a disk of Linux is told that nothing is wrong */
    g_string_append_printf (text, "\n\n%s",
                            _("The table calls it a partition of Windows, and it holds a filesystem of Linux: the programs of some years ago marked them so. Nothing is wrong, and nothing needs to be changed."));
  else if (p->type == NULL)
    g_string_append_printf (text, "\n\n%s",
                            _("No filesystem was found in it: empty, never formatted, or of a kind that is not known here."));
  return g_string_free (text, FALSE);
}

static gboolean
tooltip (GtkWidget *widget, gint x, gint y, gboolean keyboard,
         GtkTooltip *tip, gpointer user_data)
{
  View            *view = view_of (widget);
  const MdSegment *segment = md_disk_view_segment_at (widget, x, y);
  GString         *text = g_string_new (NULL);
  gchar           *size;

  /* the main things; the rest is in "Information" (a double click) */
  if (segment == NULL)
    {
      const MdDisk *disk = view->disk;

      size = md_size_text (disk->size);
      g_string_append_printf (text, "%s  —  %s\n%s", md_disk_title (disk), size, disk->name);
      g_free (size);
      if (disk->serial != NULL)
        g_string_append_printf (text, "  ·  %s", disk->serial);
      if (view->scale > 0 && view->scale < 0.995)
        g_string_append_printf (text, _("\n%d%% of the largest disk here"),
                                MAX (1, (gint) round (view->scale * 100)));
    }
  else if (segment->partition == NULL)
    {
      gchar *begins = offset_text (segment->start);

      size = md_size_text (segment->size);
      g_string_append_printf (text, _("Free space: %s, from %s. A partition that was copied can be pasted here."),
                              size, begins);
      g_free (begins);
      g_free (size);
    }
  else
    {
      const MdPartition *p = segment->partition;
      const gchar       *about = NULL;

      md_partition_role (p, &about);
      size = md_size_text (p->size);
      g_string_append_printf (text, "%s  —  %s", p->name, what (p, FALSE));
      if (p->label != NULL)
        g_string_append_printf (text, "  “%s”", p->label);
      g_string_append_printf (text, "\n%s", size);
      g_free (size);
      if (p->used >= 0 && p->size > 0)
        {
          size = md_size_text ((guint64) p->used);
          g_string_append_printf (text, _(", %s in use (%d%%)"), size,
                                  (gint) round (100.0 * p->used / p->size));
          g_free (size);
        }
      if (p->mount != NULL)
        g_string_append_printf (text, _("\nmounted on %s"), p->mount);
      if (about != NULL && p->type == NULL)
        g_string_append_printf (text, "\n%s", _(about));
    }
  if (segment == NULL || segment->partition != NULL)
    g_string_append_printf (text, "\n%s", _("Double click: everything about it."));
  gtk_tooltip_set_text (tip, text->str);
  g_string_free (text, TRUE);
  return TRUE;
}

/* A partition as a bar of its own: how much of it is in use. */
static gboolean
draw_usage (GtkWidget *widget, cairo_t *cr, gpointer user_data)
{
  const MdPartition *p = user_data;
  gint     width = gtk_widget_get_allocated_width (widget);
  gint     height = gtk_widget_get_allocated_height (widget);
  gdouble  part = p->used >= 0 && p->size > 0 ? MIN (1.0, (gdouble) p->used / (gdouble) p->size) : -1;
  GdkRGBA  colour;

  md_type_colour (p->type, &colour);
  rounded (cr, 0.5, 0.5, width - 1, height - 1, RADIUS);
  cairo_set_source_rgba (cr, colour.red, colour.green, colour.blue, part < 0 ? 0.85 : 0.38);
  cairo_fill (cr);
  if (part >= 0)
    {
      cairo_save (cr);
      rounded (cr, 0.5, 0.5, width - 1, height - 1, RADIUS);
      cairo_clip (cr);
      cairo_rectangle (cr, 0, 0, MAX (3.0, width * part), height);
      gdk_cairo_set_source_rgba (cr, &colour);
      cairo_fill (cr);
      cairo_restore (cr);
    }
  return FALSE;
}

GtkWidget *
md_partition_bar_new (const MdPartition *partition)
{
  GtkWidget *bar = gtk_drawing_area_new ();

  gtk_widget_set_size_request (bar, 420, 26);
  g_signal_connect (bar, "draw", G_CALLBACK (draw_usage), (gpointer) partition);
  return bar;
}

void
md_disk_view_set_scale (GtkWidget *widget, gdouble scale)
{
  View *view = view_of (widget);

  if (view->scale == scale)
    return;
  view->scale = scale;
  gtk_widget_queue_draw (widget);
}

GtkWidget *
md_disk_view_new (const MdDisk *disk)
{
  GtkWidget *widget = gtk_drawing_area_new ();
  View      *view = g_new0 (View, 1);

  view->disk = disk;
  view->piece = -1;
  view->segments = md_disk_segments (disk);
  view->edges = g_array_new (FALSE, FALSE, sizeof (gdouble));
  g_object_set_data_full (G_OBJECT (widget), "md-view", view, view_free);
  gtk_widget_set_size_request (widget, 560, VIEW_HEIGHT);
  gtk_widget_set_has_tooltip (widget, TRUE);
  gtk_widget_add_events (widget, GDK_BUTTON_PRESS_MASK);
  g_signal_connect (widget, "draw", G_CALLBACK (draw), NULL);
  g_signal_connect (widget, "query-tooltip", G_CALLBACK (tooltip), NULL);
  return widget;
}

const MdDisk *
md_disk_view_get_disk (GtkWidget *widget)
{
  return view_of (widget)->disk;
}

void
md_disk_view_set_selected (GtkWidget *widget, gboolean selected)
{
  view_of (widget)->selected = selected;
  gtk_widget_queue_draw (widget);
}

gboolean
md_disk_view_get_selected (GtkWidget *widget)
{
  return view_of (widget)->selected;
}

void
md_disk_view_set_copied (GtkWidget *widget, gboolean copied)
{
  view_of (widget)->copied = copied;
  gtk_widget_queue_draw (widget);
}

void
md_disk_view_set_disk (GtkWidget *widget, const MdDisk *disk)
{
  View *view = view_of (widget);

  view->disk = disk;
  g_array_unref (view->segments);
  view->segments = md_disk_segments (disk);
  gtk_widget_queue_draw (widget);
}

gboolean
md_disk_view_piece_span (GtkWidget *widget, gdouble *left, gdouble *edge, gdouble *right,
                         gdouble *middle)
{
  View *view = view_of (widget);
  guint i;

  if (view->piece < 0)
    return FALSE;
  lay_out (view, gtk_widget_get_allocated_width (widget) - 2 * PAD);
  for (i = 0; i < view->segments->len; i++)
    if (g_array_index (view->segments, MdSegment, i).start == (guint64) view->piece)
      {
        *left = g_array_index (view->edges, gdouble, i);
        *edge = *right = g_array_index (view->edges, gdouble, i + 1);
        if (i + 1 < view->segments->len &&
            g_array_index (view->segments, MdSegment, i + 1).partition == NULL)
          *right = g_array_index (view->edges, gdouble, i + 2);
        *middle = BAR_TOP + BAR_HEIGHT / 2.0;
        return TRUE;
      }
  return FALSE;
}

void
md_disk_view_set_piece (GtkWidget *widget, gint64 start)
{
  view_of (widget)->piece = start;
  gtk_widget_queue_draw (widget);
}

void
md_disk_view_set_copied_partition (GtkWidget *widget, const gchar *name)
{
  View *view = view_of (widget);

  g_free (view->copied_partition);
  view->copied_partition = g_strdup (name);
  gtk_widget_queue_draw (widget);
}

void
md_disk_view_set_note (GtkWidget *widget, const gchar *note, gboolean warning)
{
  View *view = view_of (widget);

  g_free (view->note);
  view->note = g_strdup (note);
  view->note_warning = warning;
  gtk_widget_queue_draw (widget);
}
