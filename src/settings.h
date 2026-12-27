/* settings.h - what the program remembers from one run to the next: the
 * language. In manzolo-disks/settings.ini, in the folder of the settings of
 * the user. */
#ifndef MANZOLO_DISKS_SETTINGS_H
#define MANZOLO_DISKS_SETTINGS_H

#include <glib.h>

/* The language to speak: the one chosen in the window, else the one of
 * MANZOLO_DISKS_LANGUAGE (a rescue system tells its own there), else
 * English. */
const gchar *md_settings_language (void);
/* FALSE when it cannot be written: it is then only for this run. */
gboolean     md_settings_keep_language (const gchar *language);

#endif
