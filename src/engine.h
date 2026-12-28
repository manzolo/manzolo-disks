/* engine.h - the work is done by manzolo-disk-clone, run without its menus.
 * Here: how it is asked, and how what it answers is read. See the top of
 * its batch.sh for the lines it writes. */
#ifndef MANZOLO_DISKS_ENGINE_H
#define MANZOLO_DISKS_ENGINE_H

#include <gio/gio.h>

typedef enum {
  MD_DISK_TO_DISK,
  MD_DISK_TO_IMAGE,
  MD_IMAGE_TO_DISK,
  MD_IMAGE_TO_IMAGE,
  MD_PARTITION,         /* a partition into the free space of a disk */
  MD_NEW_PARTITION,     /* a new one in the free space of a disk */
  MD_DELETE_PARTITION,
  MD_EDIT_PARTITION,    /* the label of its filesystem, its name */
  MD_PARTITION_TO_IMAGE
} MdOperation;

/* One thing asked to the tool. */
typedef struct {
  MdOperation operation;
  gchar      *source;     /* a disk; for what is about one partition, that */
  gchar      *target;     /* a disk */
  gchar      *image;      /* a file */
  gchar      *dir;        /* where the new image goes */
  gchar      *name;       /* its name */
  gchar      *format;     /* qcow2, vmdk, vdi, raw, vpc, qcow2-compress */
  gboolean    keep_ids;   /* disk to disk: partition by partition; a
                           * partition: with the identifiers it had */
  gboolean    full;       /* disk to image: every byte */
  gint64      at;         /* a partition: a byte of the free space, or -1 */
  gboolean    grow;       /* a partition: as large as that free space */
  gint64      size;       /* a new partition: its bytes, or -1 for all the space */
  gchar      *fs;         /* a new partition: ext4, ntfs, ..., none */
  gchar      *label;      /* of the filesystem; NULL: not told ("" takes it away) */
  gchar      *part_name;  /* of the partition in a GPT; NULL: not told */
  GPtrArray  *tokens;     /* the questions answered yes */
} MdJob;

MdJob *md_job_new (MdOperation operation);
void   md_job_free (MdJob *job);
/* Yes to the question with this token. */
void   md_job_approve (MdJob *job, const gchar *token);

/* The arguments for the tool: "--batch", ... Free with g_strfreev. */
gchar **md_job_arguments (const MdJob *job);

/* A line of the tool that begins with "@@". */
typedef enum { MD_EVENT_MESSAGE, MD_EVENT_CONFIRM, MD_EVENT_PID } MdEventKind;
typedef struct {
  MdEventKind kind;
  gchar      *token;      /* of a question */
  gchar      *title;
  gchar      *text;       /* its new lines are new lines */
  gint        pid;
} MdEvent;

/* FALSE for a line that is not one of those. Clear with md_event_clear. */
gboolean md_event_parse (const gchar *line, MdEvent *event);
void     md_event_clear (MdEvent *event);

/* How far a line of pv, of qemu-img or of partclone says the work is, 0 to
 * 1; negative when it says nothing of it. */
gdouble md_progress_of (const gchar *line);

/* The command that runs the tool with these arguments as root: as it is for
 * root, through "sudo -n" where that asks nothing, else through pkexec.
 * MANZOLO_DISKS_HELPER names another tool, run as it is (the tests).
 * NULL when the tool is not installed. Free with g_strfreev. */
gchar **md_command (gchar **arguments);

/* A run of the tool. Everything is called in the main loop. */
typedef struct _MdRun MdRun;
typedef struct {
  /* a line it wrote that is not an event */
  void (*line) (const gchar *line, gpointer data);
  void (*progress) (gdouble fraction, gpointer data);
  void (*event) (const MdEvent *event, gpointer data);
  /* the end: 0 done, 3 a question waits for its yes, else refused or failed */
  void (*done) (gint status, gpointer data);
} MdRunCallbacks;

MdRun *md_run_start (gchar **arguments, const MdRunCallbacks *callbacks,
                     gpointer data, GError **error);
/* Asks the tool to stop: `done` comes when it has. */
void   md_run_stop (MdRun *run);
/* Everything the tool wrote, for who wants to read it after. */
const gchar *md_run_output (MdRun *run);
void   md_run_free (MdRun *run);

/* The text of "--list", read at once. NULL and an error when it cannot be. */
gchar *md_list_disks (GError **error);

/* The number the kernel gives to a disk when it comes, never given twice:
 * another disk under the same name has another one, whatever it says of
 * itself. NULL when the disk is not there. Free with g_free. */
const gchar *md_sys_root (void);
gchar *md_disk_sequence (const gchar *disk);

#endif
