/* window.h - the window: the disks one under the other, and what can be
 * done with them. */
#ifndef MANZOLO_DISKS_WINDOW_H
#define MANZOLO_DISKS_WINDOW_H

#include <gtk/gtk.h>

#include "engine.h"

GtkWidget *md_window_new (GtkApplication *app);

/* Reads the disks again. */
void       md_window_refresh (GtkWidget *window);
/* TRUE while the disks are being read, or the tool is at work. */
gboolean   md_window_is_busy (GtkWidget *window);
/* Chooses a disk by name, as a click on it does. FALSE: no such disk. */
gboolean   md_window_select (GtkWidget *window, const gchar *disk);
/* Chooses a piece of a disk, as a click on it does: a partition by its name,
 * or free space ("free": the first of the disk, "free2": the second...).
 * FALSE: no such piece. */
gboolean   md_window_select_piece (GtkWidget *window, const gchar *disk,
                                   const gchar *piece);
/* The name of the disk chosen, or NULL. */
const gchar *md_window_selected (GtkWidget *window);
/* Asks the tool for this, with its questions and its progress. The job
 * becomes of the window. */
void       md_window_start (GtkWidget *window, MdJob *job);

/* What the page shown while the disks are read says now: which disk or
 * partition the tool told last (the tests). */
const gchar *md_window_reading (GtkWidget *window);

#endif
