/* diskview.h - a disk drawn as a bar: its partitions by where they are and
 * how large, each filled for what is in use in it. */
#ifndef MANZOLO_DISKS_DISKVIEW_H
#define MANZOLO_DISKS_DISKVIEW_H

#include <gtk/gtk.h>

#include "model.h"

/* The disk is not copied: it must live as long as the widget shows it. */
GtkWidget    *md_disk_view_new (const MdDisk *disk);
const MdDisk *md_disk_view_get_disk (GtkWidget *view);
/* The one the next action is about. */
void          md_disk_view_set_selected (GtkWidget *view, gboolean selected);
gboolean      md_disk_view_get_selected (GtkWidget *view);
/* The one that was copied, and waits to be pasted. */
void          md_disk_view_set_copied (GtkWidget *view, gboolean copied);
/* A few words under the bar, or NULL: what a paste here would do. */
void          md_disk_view_set_note (GtkWidget *view, const gchar *note,
                                     gboolean warning);
/* The piece of the disk that is chosen, by the byte it begins at; -1: none,
 * the disk as a whole. */
void          md_disk_view_set_piece (GtkWidget *view, gint64 start);
/* Another disk in the same drawing: what is being decided, as it changes. */
void          md_disk_view_set_disk (GtkWidget *view, const MdDisk *disk);
/* Where the chosen piece is drawn: its left and right edge, where the free
 * space after it ends (its own right edge, if there is none), and the middle
 * of the bar. FALSE if no piece is chosen. */
gboolean      md_disk_view_piece_span (GtkWidget *view, gdouble *left, gdouble *edge,
                                       gdouble *right, gdouble *middle);
/* The partition that was copied, by name, or NULL. */
void          md_disk_view_set_copied_partition (GtkWidget *view,
                                                 const gchar *name);
/* The piece drawn at that point of the widget (a partition or free space),
 * or NULL. It lives as long as the widget. */
const MdSegment *md_disk_view_segment_at (GtkWidget *view, gdouble x,
                                          gdouble y);
/* The partition drawn at that point of the widget, or NULL. */
const MdPartition *md_disk_view_partition_at (GtkWidget *view, gdouble x,
                                              gdouble y);

/* How large the disk is beside the largest one shown, 0 to 1: a small gauge
 * says it, since every bar is as long as the others. 0: no gauge. */
void       md_disk_view_set_scale (GtkWidget *view, gdouble scale);
/* A partition as a bar of its own, filled for what is in use. The partition
 * must live as long as the widget. */
GtkWidget *md_partition_bar_new (const MdPartition *partition);

/* What is known of a disk, and of one of its partitions, a line each, "what: value": first
 * a line that names it, last, after an empty line, what there is to say of it
 * in words. It is what "Information" shows. Free with g_free. */
gchar *md_disk_view_about_disk (const MdDisk *disk);
gchar *md_disk_view_about_partition (const MdDisk *disk,
                                     const MdPartition *partition);

/* The colour of a kind of filesystem (NULL: nothing known). */
void         md_type_colour (const gchar *type, GdkRGBA *colour);
/* The kinds that have a colour of their own, for the legend; NULL ends. */
extern const gchar * const md_types_with_colour[];

#endif
