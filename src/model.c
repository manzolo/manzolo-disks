/* model.c - see model.h. */
#include "model.h"
#include "i18n.h"

#include <string.h>

/* Space of no partition smaller than this is how partitions are aligned,
 * not room for something. */
#define FREE_MIN (2 * 1024 * 1024)
/* What a GPT keeps for itself at the end of a disk: 33 sectors of 512 bytes. */
#define GPT_TAIL (33 * 512)

static gchar *
field (const gchar *text)
{
  return text == NULL || *text == '\0' || strcmp (text, "-") == 0
             ? NULL : g_strdup (text);
}

static void
partition_free (gpointer data)
{
  MdPartition *p = data;

  g_free (p->name);
  g_free (p->type);
  g_free (p->mount);
  g_free (p->kind);
  g_free (p->label);
  g_free (p->part_name);
  g_free (p);
}

static void
disk_free (gpointer data)
{
  MdDisk *d = data;

  g_free (d->name);
  g_free (d->table);
  g_free (d->bus);
  g_free (d->serial);
  g_free (d->sequence);
  g_free (d->model);
  g_ptr_array_unref (d->partitions);
  g_free (d);
}

static gint
by_start (gconstpointer a, gconstpointer b)
{
  const MdPartition *pa = *(MdPartition * const *) a;
  const MdPartition *pb = *(MdPartition * const *) b;

  return pa->start < pb->start ? -1 : pa->start > pb->start;
}

static gint
by_name (gconstpointer a, gconstpointer b)
{
  const MdDisk *da = *(MdDisk * const *) a, *db = *(MdDisk * const *) b;

  return strcmp (da->name, db->name);
}

MdDisk *
md_disks_find (GPtrArray *disks, const gchar *name)
{
  guint i;

  for (i = 0; disks != NULL && name != NULL && i < disks->len; i++)
    {
      MdDisk *d = g_ptr_array_index (disks, i);

      if (strcmp (d->name, name) == 0)
        return d;
    }
  return NULL;
}

GPtrArray *
md_disks_parse (const gchar *text)
{
  GPtrArray *disks = g_ptr_array_new_with_free_func (disk_free);
  gchar    **lines = g_strsplit (text != NULL ? text : "", "\n", -1);
  gchar    **line;
  guint      i;

  for (line = lines; *line != NULL; line++)
    {
      gchar **f = g_strsplit (*line, "\t", -1);
      guint   n = g_strv_length (f);

      if (n >= 11 && strcmp (f[0], "disk") == 0 && g_str_has_prefix (f[1], "/dev/"))
        {
          MdDisk *d = g_new0 (MdDisk, 1);

          d->name = g_strdup (f[1]);
          d->size = g_ascii_strtoull (f[2], NULL, 10);
          d->sector = (guint) g_ascii_strtoull (f[3], NULL, 10);
          d->table = field (f[4]);
          d->system = strcmp (f[5], "yes") == 0;
          d->removable = strcmp (f[6], "1") == 0;
          d->rotates = strcmp (f[7], "1") == 0;
          d->bus = field (f[8]);
          d->serial = field (f[9]);
          d->model = field (f[10]);
          d->partitions = g_ptr_array_new_with_free_func (partition_free);
          g_ptr_array_add (disks, d);
        }
      else if (n >= 11 && strcmp (f[0], "part") == 0)
        {
          MdDisk *d = md_disks_find (disks, f[2]);

          if (d != NULL)
            {
              MdPartition *p = g_new0 (MdPartition, 1);

              p->name = g_strdup (f[1]);
              p->number = (gint) g_ascii_strtoll (f[3], NULL, 10);
              p->start = g_ascii_strtoull (f[4], NULL, 10);
              p->size = g_ascii_strtoull (f[5], NULL, 10);
              p->type = field (f[6]);
              p->used = strcmp (f[7], "-") == 0 || *f[7] == '\0'
                            ? -1 : (gint64) g_ascii_strtoull (f[7], NULL, 10);
              /* More in use than there is: nothing is known. */
              if (p->used > (gint64) p->size)
                p->used = -1;
              p->mount = field (f[8]);
              p->kind = field (f[9]);
              p->label = field (f[10]);
              /* told since manzolo-disk-clone 2.10 */
              p->part_name = n >= 12 ? field (f[11]) : NULL;
              g_ptr_array_add (d->partitions, p);
            }
        }
      g_strfreev (f);
    }
  g_strfreev (lines);

  g_ptr_array_sort (disks, by_name);
  for (i = 0; i < disks->len; i++)
    g_ptr_array_sort (((MdDisk *) g_ptr_array_index (disks, i))->partitions,
                      by_start);
  return disks;
}

GArray *
md_disk_segments (const MdDisk *disk)
{
  GArray *segments = g_array_new (FALSE, TRUE, sizeof (MdSegment));
  guint64 at = 0;
  guint   i;

  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);
      MdSegment          s = { NULL, 0, 0 };

      /* An extended partition holds the logical ones: it is not a piece. */
      if (i + 1 < disk->partitions->len && p->size > 0)
        {
          const MdPartition *next = g_ptr_array_index (disk->partitions, i + 1);

          if (next->start >= p->start && next->start < p->start + p->size)
            {
              /* the free space before it ends where it begins */
              if (p->start > at && p->start - at >= FREE_MIN)
                {
                  s.start = at;
                  s.size = p->start - at;
                  g_array_append_val (segments, s);
                }
              at = MAX (at, p->start);
              continue;
            }
        }
      if (p->start > at && p->start - at >= FREE_MIN)
        {
          s.start = at;
          s.size = p->start - at;
          g_array_append_val (segments, s);
        }
      s.partition = p;
      s.start = p->start;
      s.size = p->size;
      g_array_append_val (segments, s);
      at = MAX (at, p->start + p->size);
    }
  if (disk->size > at && disk->size - at >= FREE_MIN)
    {
      MdSegment s = { NULL, at, disk->size - at };

      g_array_append_val (segments, s);
    }
  return segments;
}

guint64
md_free_room (const MdDisk *disk, const MdSegment *segment)
{
  const guint64 mib = 1024 * 1024;
  guint64 begin, end;

  if (segment->partition != NULL)
    return 0;
  /* free space inside an extended partition is for logical ones: not here */
  for (guint i = 0; i + 1 < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);
      const MdPartition *next = g_ptr_array_index (disk->partitions, i + 1);

      if (next->start >= p->start && next->start < p->start + p->size &&
          segment->start >= p->start && segment->start < p->start + p->size)
        return 0;
    }
  begin = MAX (mib, (segment->start + mib - 1) / mib * mib);
  end = segment->start + segment->size;
  if (end + mib > disk->size)
    end = disk->size > mib ? disk->size - mib : 0;
  return end > begin ? end - begin : 0;
}

gboolean
md_disk_free_for (const MdDisk *disk, guint64 size, MdSegment *found)
{
  GArray   *segments = md_disk_segments (disk);
  MdSegment best = { NULL, 0, 0 };
  guint64   most = 0;
  gboolean  fits = FALSE;
  guint     i;

  for (i = 0; i < segments->len && !fits; i++)
    {
      const MdSegment *s = &g_array_index (segments, MdSegment, i);
      guint64          room = md_free_room (disk, s);

      if (room >= size || room > most)
        {
          best = *s;
          most = room;
          fits = room >= size && room > 0;
        }
    }
  g_array_unref (segments);
  *found = best;
  return fits;
}

guint64
md_disk_end (const MdDisk *disk)
{
  guint64 end = 0;
  guint   i;

  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);

      end = MAX (end, p->start + p->size);
    }
  return end;
}

guint64
md_disk_used (const MdDisk *disk)
{
  GArray *segments = md_disk_segments (disk);
  guint64 used = 0;
  guint   i;

  for (i = 0; i < segments->len; i++)
    {
      const MdSegment *s = &g_array_index (segments, MdSegment, i);

      if (s->partition != NULL)
        used += s->partition->used >= 0 ? (guint64) s->partition->used : s->size;
    }
  g_array_unref (segments);
  return used;
}

const gchar *
md_partition_role (const MdPartition *partition, const gchar **about)
{
  static const struct { const gchar *has, *role, *about; } known[] = {
    { "microsoft reserved", "MSR",
      N_("Reserved by Windows (MSR): a small space with no filesystem, that Windows keeps beside its partitions. It is empty, and it is as it should be.") },
    { "bios boot", "BIOS boot",
      N_("BIOS boot: where GRUB keeps its code on a GPT disk started the old way. It has no filesystem.") },
    { "efi system", "EFI",
      N_("EFI system partition: what the computer starts from. It should be FAT: here no filesystem was found.") },
    { "extended", "extended",
      N_("Extended partition: the box that holds the logical partitions of an MBR disk. It has no data of its own.") },
    { "ext'd", "extended",
      N_("Extended partition: the box that holds the logical partitions of an MBR disk. It has no data of its own.") },
    { "swap", "swap", N_("Swap: memory on disk for Linux. It holds no files.") },
    { "lvm", "LVM", N_("A physical volume of LVM: its volumes are disks of their own.") },
    { "raid", "RAID", N_("A member of a RAID: the array is a disk of its own.") },
    { "luks", "LUKS", N_("Encrypted (LUKS): what is inside is known only when it is unlocked.") },
    { "recovery", "recovery", N_("A recovery partition of the maker or of Windows.") },
    { "prep", "PReP boot", N_("PowerPC PReP boot: a starting partition, with no filesystem.") },
    { "microsoft storage spaces", "Storage Spaces", N_("A member of Windows Storage Spaces.") },
    { "microsoft ldm", "LDM", N_("A Windows dynamic disk (LDM): its volumes are not read here.") },
    { "apple apfs", "APFS", N_("Apple APFS: not read here.") },
    { "zfs", "ZFS", N_("A member of a ZFS pool.") },
    { "ceph", "Ceph", N_("A Ceph partition.") },
    { "chromeos kernel", "ChromeOS kernel", N_("A ChromeOS kernel: no filesystem.") },
  };
  gchar       *kind;
  const gchar *role = NULL;
  guint        i;

  if (about != NULL)
    *about = NULL;
  if (partition == NULL || partition->kind == NULL)
    return NULL;
  kind = g_ascii_strdown (partition->kind, -1);
  /* "Linux extended boot" is a partition with files, not a box of others */
  if (strstr (kind, "extended boot") == NULL)
    for (i = 0; i < G_N_ELEMENTS (known) && role == NULL; i++)
      if (strstr (kind, known[i].has) != NULL)
        {
          role = known[i].role;
          if (about != NULL)
            *about = known[i].about;
        }
  g_free (kind);
  return role;
}

gchar *
md_size_text (guint64 bytes)
{
  static const gchar *units[] = { "B", "kB", "MB", "GB", "TB", "PB" };
  gdouble value = (gdouble) bytes;
  guint   unit = 0;

  while (value >= 999.5 && unit < G_N_ELEMENTS (units) - 1)
    {
      value /= 1000.0;
      unit++;
    }
  /* 1.5 GB, 34 GB, 250 GB: a decimal only where it tells something. */
  if (unit > 0 && value < 9.95)
    return g_strdup_printf ("%.1f %s", value, units[unit]);
  return g_strdup_printf ("%.0f %s", value, units[unit]);
}

const gchar *
md_disk_title (const MdDisk *disk)
{
  return disk->model != NULL ? disk->model : disk->name;
}

MdFit
md_fit (const MdDisk *source, guint64 target_size)
{
  guint64 end = md_disk_end (source);

  if (target_size >= source->size)
    return MD_FIT_YES;
  if (g_strcmp0 (source->table, "gpt") == 0)
    end += GPT_TAIL;
  if (end == 0)
    return MD_FIT_NO;
  if (end <= target_size)
    return MD_FIT_PARTITIONS;
  return md_disk_least (source) <= target_size ? MD_FIT_SHRINK : MD_FIT_NO;
}

#define MIB ((guint64) 1024 * 1024)

guint64
md_disk_least (const MdDisk *disk)
{
  guint64 least = MIB;
  guint   i;

  for (i = 0; i < disk->partitions->len; i++)
    {
      const MdPartition *p = g_ptr_array_index (disk->partitions, i);
      guint64            size = p->size;
      gchar             *kind = g_ascii_strdown (p->kind != NULL ? p->kind : "", -1);

      if (p->type != NULL && p->size >= 2048 * MIB &&
          (g_str_has_prefix (p->type, "ext") || strcmp (p->type, "ntfs") == 0) &&
          strstr (kind, "recovery") == NULL)
        {
          /* not known: the tool can measure it, so it is not a no from here */
          guint64 used = p->used >= 0 ? (guint64) p->used : 0;
          guint64 need = used + MAX (used / 10, 256 * MIB);

          size = MIN (size, need);
        }
      g_free (kind);
      /* each begins on a megabyte */
      least += (size + MIB - 1) / MIB * MIB;
    }
  if (g_strcmp0 (disk->table, "gpt") == 0)
    least += GPT_TAIL;
  return least;
}

MdPlan *
md_plan_parse (const gchar *text)
{
  MdPlan  *plan = NULL;
  gchar  **lines = g_strsplit (text != NULL ? text : "", "\n", -1);
  gchar  **line;

  for (line = lines; *line != NULL; line++)
    {
      gchar **f = g_strsplit (*line, "\t", -1);
      guint   n = g_strv_length (f);

      if (n >= 2 && strcmp (f[0], "plan") == 0 && plan == NULL)
        {
          plan = g_new0 (MdPlan, 1);
          plan->parts = g_array_new (FALSE, TRUE, sizeof (MdPlanPart));
          if (strcmp (f[1], "as-it-is") == 0)
            plan->kind = MD_PLAN_AS_IT_IS;
          else if (strcmp (f[1], "fit") == 0)
            plan->kind = MD_PLAN_FIT;
          else
            {
              plan->kind = MD_PLAN_NO;
              plan->reason = g_strdup (n >= 3 ? f[2] : "");
            }
        }
      else if (n >= 6 && strcmp (f[0], "part") == 0 && plan != NULL)
        {
          MdPlanPart part;

          part.number = (gint) g_ascii_strtoll (f[1], NULL, 10);
          part.start = g_ascii_strtoull (f[2], NULL, 10);
          part.size = g_ascii_strtoull (f[3], NULL, 10);
          part.was = g_ascii_strtoull (f[4], NULL, 10);
          part.shrunk = strcmp (f[5], "shrunk") == 0;
          g_array_append_val (plan->parts, part);
        }
      g_strfreev (f);
    }
  g_strfreev (lines);
  /* a plan to lay out again with nothing in it is not one */
  if (plan != NULL && plan->kind == MD_PLAN_FIT && plan->parts->len == 0)
    g_clear_pointer (&plan, md_plan_free);
  return plan;
}

const MdPlanPart *
md_plan_part (const MdPlan *plan, gint number)
{
  guint i;

  for (i = 0; plan != NULL && i < plan->parts->len; i++)
    if (g_array_index (plan->parts, MdPlanPart, i).number == number)
      return &g_array_index (plan->parts, MdPlanPart, i);
  return NULL;
}

void
md_plan_free (MdPlan *plan)
{
  if (plan == NULL)
    return;
  g_free (plan->reason);
  g_array_unref (plan->parts);
  g_free (plan);
}

gchar *
md_reading_text (const gchar *line)
{
  gchar **fields;
  gchar  *text = NULL;

  if (!g_str_has_prefix (line, "disk\t") && !g_str_has_prefix (line, "reading\t"))
    return NULL;
  fields = g_strsplit (line, "\t", -1);
  if (g_strv_length (fields) >= 3 && strcmp (fields[0], "reading") == 0 &&
      strcmp (fields[2], "-") != 0 && strcmp (fields[2], "disk") != 0)
    text = g_strdup_printf (_("Reading %s (%s)…"), fields[1], fields[2]);
  else if (g_strv_length (fields) >= 2 && *fields[1] != '\0')
    text = g_strdup_printf (_("Reading %s…"), fields[1]);
  g_strfreev (fields);
  return text;
}
