/* model.h - the disks and their partitions, as "manzolo-disk-clone --list"
 * tells them. No window here: only what is known, and what follows from it. */
#ifndef MANZOLO_DISKS_MODEL_H
#define MANZOLO_DISKS_MODEL_H

#include <glib.h>

typedef struct {
  gchar  *name;         /* /dev/sda1 */
  gint    number;
  guint64 start, size;  /* bytes */
  gchar  *type;         /* "ext4", or NULL when nothing is known */
  gint64  used;         /* bytes, or -1 when nothing tells */
  gchar  *mount;        /* where it is mounted, or NULL */
  gchar  *kind;         /* "EFI System", or NULL */
  gchar  *label;        /* of the filesystem, or NULL */
  gchar  *part_name;    /* in a GPT, or NULL */
} MdPartition;

typedef struct {
  gchar     *name;      /* /dev/sda */
  guint64    size;      /* bytes */
  guint      sector;
  gchar     *table;     /* "gpt", "dos", or NULL */
  gboolean   system;    /* the running system is on it */
  gboolean   removable, rotates;
  gchar     *bus, *serial, *model;   /* or NULL */
  gchar     *sequence;  /* what the kernel counts it as (md_disk_sequence), or NULL */
  GPtrArray *partitions;             /* of MdPartition, by where they begin */
} MdDisk;

/* A piece of a disk, in the order of the disk: a partition, or space that
 * belongs to none (partition NULL). */
typedef struct {
  const MdPartition *partition;
  guint64            start, size;
} MdSegment;

/* The disks of the text of "--list", by name. Lines that are not understood
 * are left out. Free with g_ptr_array_unref. */
GPtrArray *md_disks_parse (const gchar *text);
MdDisk    *md_disks_find (GPtrArray *disks, const gchar *name);

/* The pieces of the disk: its partitions and the free space between them,
 * what is smaller than two megabytes left out. Free with g_array_unref. */
GArray *md_disk_segments (const MdDisk *disk);

/* The room a partition can be given in a piece of free space: it begins on
 * a megabyte, not in the first one, and leaves the last megabyte of the
 * disk to its table. 0 for a piece that is a partition, and for free space
 * inside an extended partition. */
guint64 md_free_room (const MdDisk *disk, const MdSegment *segment);

/* The first free space of the disk with room for `size` bytes, written in
 * `found`. FALSE when there is none: `found` is then the one with the most
 * room (its size 0 for a disk with no free space at all). */
gboolean md_disk_free_for (const MdDisk *disk, guint64 size, MdSegment *found);

/* Where the last partition ends, in bytes; 0 for a disk with none. */
guint64 md_disk_end (const MdDisk *disk);
/* The bytes in use in its partitions; where nothing tells, the whole
 * partition counts. */
guint64 md_disk_used (const MdDisk *disk);

/* What a partition is, in a word or two, where no filesystem tells: "MSR",
 * "BIOS boot", "extended", from the kind its table gives it. NULL when the
 * kind is one that holds files (or there is none): then nothing is known of
 * what is in it. `about`, if not NULL, gets a sentence on what such a
 * partition is for (in English, to be translated), or NULL. */
const gchar *md_partition_role (const MdPartition *partition, const gchar **about);

/* "250 GB", "512 MB": as written on the box of a disk. Free with g_free. */
gchar *md_size_text (guint64 bytes);
/* "Samsung SSD 850", or the name of the device when the model is not known. */
const gchar *md_disk_title (const MdDisk *disk);

/* Can what is on `source` go on `target`? What the window says before the
 * tool is asked, which decides. */
typedef enum {
  MD_FIT_YES,           /* the target is as large, or larger */
  MD_FIT_PARTITIONS,    /* smaller, but the partitions end before its end */
  MD_FIT_SHRINK,        /* they would, with those that hold data made smaller */
  MD_FIT_NO             /* the partitions do not fit */
} MdFit;
MdFit md_fit (const MdDisk *source, guint64 target_size);

/* The bytes the partitions of the disk need at least on another one, those
 * with data (ext, NTFS, of 2 GiB or more, not a recovery one) made as small
 * as what they hold and a margin. A guess from what is in use: the tool
 * measures. */
guint64 md_disk_least (const MdDisk *disk);

/* What "manzolo-disk-clone --plan" answers: how a disk would be laid out on
 * another, partition by partition. */
typedef enum {
  MD_PLAN_AS_IT_IS,     /* the partitions go where they are */
  MD_PLAN_FIT,          /* they are laid out again: see the parts */
  MD_PLAN_NO            /* it cannot be done: see the reason */
} MdPlanKind;
typedef struct {
  gint     number;
  guint64  start, size;   /* on the target, bytes */
  guint64  was;           /* its size on the source */
  gboolean shrunk;
} MdPlanPart;
typedef struct {
  MdPlanKind kind;
  gchar     *reason;      /* of a no, in the words of the tool */
  GArray    *parts;       /* of MdPlanPart */
} MdPlan;

/* NULL for a text that is not a plan. Free with md_plan_free. */
MdPlan           *md_plan_parse (const gchar *text);
const MdPlanPart *md_plan_part (const MdPlan *plan, gint number);
void              md_plan_free (MdPlan *plan);

/* What to tell who waits for the list, from a line of it as it comes: the
 * disk, or the partition, that the tool is looking at. NULL for a line that
 * tells nothing of it. Free with g_free. */
gchar *md_reading_text (const gchar *line);

#endif
