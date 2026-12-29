/* test-model.c - the text of "--list" becomes disks, and what follows. */
#include <string.h>

#include "diskview.h"
#include "model.h"

#define MB (1024ULL * 1024ULL)
#define GB (1000ULL * 1000ULL * 1000ULL)

static const gchar LIST[] =
    "disk\t/dev/sdb\t50000000000\t512\tgpt\tno\t1\t0\tusb\tSER2\tZefiro SSD 50\n"
    "disk\t/dev/sda\t250000000000\t512\tgpt\tyes\t0\t1\tsata\tSER1\tBorea SSD 250\n"
    /* the second partition before the first: the order is by where they are */
    "part\t/dev/sda2\t/dev/sda\t2\t537919488\t31000000000\text4\t16000000000\t/\tLinux filesystem\tROOT\n"
    "part\t/dev/sda1\t/dev/sda\t1\t1048576\t536870912\tvfat\t6291456\t-\tEFI System\t-\tEFI system partition\n"
    "a line of something else\n"
    "part\t/dev/sdz1\t/dev/sdz\t1\t0\t10\text4\t-\t-\t-\t-\n"
    "disk\tnot-a-device\t1\t512\t-\tno\t0\t0\t-\t-\t-\n"
    "disk\t/dev/sdc\t20000000000\t512\t-\tno\t0\t0\t-\t-\t-\n";

static void
test_parse (void)
{
  GPtrArray   *disks = md_disks_parse (LIST);
  MdDisk      *a, *c;
  MdPartition *p;

  g_assert_cmpuint (disks->len, ==, 3);
  a = g_ptr_array_index (disks, 0);
  g_assert_cmpstr (a->name, ==, "/dev/sda");
  g_assert_cmpuint (a->size, ==, 250 * GB);
  g_assert_cmpuint (a->sector, ==, 512);
  g_assert_cmpstr (a->table, ==, "gpt");
  g_assert_true (a->system);
  g_assert_false (a->removable);
  g_assert_true (a->rotates);
  g_assert_cmpstr (a->bus, ==, "sata");
  g_assert_cmpstr (a->serial, ==, "SER1");
  g_assert_cmpstr (md_disk_title (a), ==, "Borea SSD 250");
  g_assert_cmpuint (a->partitions->len, ==, 2);
  p = g_ptr_array_index (a->partitions, 0);
  g_assert_cmpstr (p->name, ==, "/dev/sda1");
  g_assert_cmpstr (p->type, ==, "vfat");
  g_assert_cmpint (p->used, ==, 6291456);
  g_assert_null (p->mount);
  g_assert_null (p->label);
  g_assert_cmpstr (p->kind, ==, "EFI System");
  g_assert_cmpstr (p->part_name, ==, "EFI system partition");
  p = g_ptr_array_index (a->partitions, 1);
  g_assert_cmpint (p->number, ==, 2);
  g_assert_cmpstr (p->mount, ==, "/");
  g_assert_cmpstr (p->label, ==, "ROOT");
  /* a line of an older tool: no name is told */
  g_assert_null (p->part_name);

  g_assert_true (((MdDisk *) g_ptr_array_index (disks, 1))->removable);
  c = md_disks_find (disks, "/dev/sdc");
  g_assert_nonnull (c);
  g_assert_null (c->table);
  g_assert_null (c->model);
  g_assert_cmpstr (md_disk_title (c), ==, "/dev/sdc");
  g_assert_cmpuint (c->partitions->len, ==, 0);
  g_assert_null (md_disks_find (disks, "/dev/sdz"));
  g_assert_null (md_disks_find (disks, NULL));
  g_ptr_array_unref (disks);

  disks = md_disks_parse (NULL);
  g_assert_cmpuint (disks->len, ==, 0);
  g_ptr_array_unref (disks);
}

static void
test_used_unknown (void)
{
  GPtrArray *disks = md_disks_parse (
      "disk\t/dev/sda\t1000000000\t512\tgpt\tno\t0\t0\t-\t-\t-\n"
      "part\t/dev/sda1\t/dev/sda\t1\t1048576\t100000000\text4\t-\t-\t-\t-\n"
      /* more in use than there is: not believed */
      "part\t/dev/sda2\t/dev/sda\t2\t200000000\t100000000\text4\t900000000\t-\t-\t-\n"
      "part\t/dev/sda3\t/dev/sda\t3\t400000000\t100000000\tswap\t0\t-\t-\t-\n");
  MdDisk *d = g_ptr_array_index (disks, 0);

  g_assert_cmpint (((MdPartition *) g_ptr_array_index (d->partitions, 0))->used, ==, -1);
  g_assert_cmpint (((MdPartition *) g_ptr_array_index (d->partitions, 1))->used, ==, -1);
  /* what is not known counts whole */
  g_assert_cmpuint (md_disk_used (d), ==, 200000000);
  g_assert_cmpuint (md_disk_end (d), ==, 500000000);
  g_ptr_array_unref (disks);

  /* A large filesystem of which nothing is known: the tool can measure it,
   * so a smaller disk is not a no from here. */
  disks = md_disks_parse (
      "disk\t/dev/sda\t100000000000\t512\tgpt\tno\t0\t0\t-\tS1\t-\n"
      "part\t/dev/sda1\t/dev/sda\t1\t1048576\t90000000000\tntfs\t-\t-\t-\t-\n");
  g_assert_cmpint (md_fit (g_ptr_array_index (disks, 0), 50000000000ULL), ==, MD_FIT_SHRINK);
  g_ptr_array_unref (disks);
}

static void
test_segments (void)
{
  GPtrArray *disks = md_disks_parse (LIST);
  MdDisk    *a = md_disks_find (disks, "/dev/sda");
  GArray    *s = md_disk_segments (a);
  MdSegment *last;

  /* EFI, root, and the free space after: the megabyte before the first
   * partition is not a piece. */
  g_assert_cmpuint (s->len, ==, 3);
  g_assert_nonnull (g_array_index (s, MdSegment, 0).partition);
  g_assert_nonnull (g_array_index (s, MdSegment, 1).partition);
  last = &g_array_index (s, MdSegment, 2);
  g_assert_null (last->partition);
  g_assert_cmpuint (last->start, ==, 537919488ULL + 31 * GB);
  g_assert_cmpuint (last->start + last->size, ==, a->size);
  g_array_unref (s);

  s = md_disk_segments (md_disks_find (disks, "/dev/sdc"));
  g_assert_cmpuint (s->len, ==, 1);
  g_assert_null (g_array_index (s, MdSegment, 0).partition);
  g_array_unref (s);
  g_ptr_array_unref (disks);

  /* A hole between two partitions; an extended one is not a piece. */
  disks = md_disks_parse (
      "disk\t/dev/sda\t10000000000\t512\tdos\tno\t0\t0\t-\t-\t-\n"
      "part\t/dev/sda1\t/dev/sda\t1\t1048576\t1000000000\text4\t1\t-\t-\t-\n"
      "part\t/dev/sda2\t/dev/sda\t2\t5000000000\t5000000000\t-\t-\t-\t-\t-\n"
      "part\t/dev/sda5\t/dev/sda\t5\t5001048576\t2000000000\tntfs\t1\t-\t-\t-\n");
  s = md_disk_segments (g_ptr_array_index (disks, 0));
  g_assert_cmpuint (s->len, ==, 4);
  g_assert_null (g_array_index (s, MdSegment, 1).partition);
  g_assert_cmpuint (g_array_index (s, MdSegment, 1).start, ==, 1048576 + 1000000000ULL);
  g_assert_cmpstr (g_array_index (s, MdSegment, 2).partition->name, ==, "/dev/sda5");
  g_assert_null (g_array_index (s, MdSegment, 3).partition);
  /* the room in the hole begins on a megabyte; inside the extended one
   * there is none, and none in a partition */
  {
    MdDisk   *d = g_ptr_array_index (disks, 0);
    MdSegment found;

    g_assert_cmpuint (md_free_room (d, &g_array_index (s, MdSegment, 1)), ==,
                      5000000000ULL - 955 * MB);
    g_assert_cmpuint (md_free_room (d, &g_array_index (s, MdSegment, 3)), ==, 0);
    g_assert_cmpuint (md_free_room (d, &g_array_index (s, MdSegment, 0)), ==, 0);
    g_assert_true (md_disk_free_for (d, 3 * GB, &found));
    g_assert_cmpuint (found.start, ==, 1048576 + 1000000000ULL);
    /* none is large enough: the one with the most room is told */
    g_assert_false (md_disk_free_for (d, 5 * GB, &found));
    g_assert_cmpuint (found.start, ==, 1048576 + 1000000000ULL);
  }
  g_array_unref (s);
  g_ptr_array_unref (disks);

  /* An empty disk: the first megabyte and the last are not given. A full
   * one has no room at all. */
  disks = md_disks_parse (
      "disk\t/dev/sda\t10000000000\t512\t-\tno\t0\t0\t-\t-\t-\n"
      "disk\t/dev/sdb\t1001048576\t512\tgpt\tno\t0\t0\t-\t-\t-\n"
      "part\t/dev/sdb1\t/dev/sdb\t1\t1048576\t1000000000\text4\t1\t-\t-\t-\n");
  {
    MdSegment found;

    g_assert_true (md_disk_free_for (g_ptr_array_index (disks, 0), 9 * GB, &found));
    g_assert_cmpuint (found.start, ==, 0);
    g_assert_cmpuint (md_free_room (g_ptr_array_index (disks, 0), &found), ==,
                      10000000000ULL - 2 * MB);
    g_assert_false (md_disk_free_for (g_ptr_array_index (disks, 0), 10 * GB, &found));
    g_assert_false (md_disk_free_for (g_ptr_array_index (disks, 1), 1, &found));
    g_assert_cmpuint (found.size, ==, 0);
  }
  g_ptr_array_unref (disks);
}

static void
size_is (guint64 bytes, const gchar *expected)
{
  gchar *text = md_size_text (bytes);

  g_assert_cmpstr (text, ==, expected);
  g_free (text);
}

static void
test_size (void)
{
  size_is (0, "0 B");
  size_is (512, "512 B");
  size_is (1500, "1.5 kB");
  size_is (512 * MB, "537 MB");
  size_is (34 * GB, "34 GB");
  size_is (250059350016ULL, "250 GB");
  size_is (1500 * GB, "1.5 TB");
  size_is (999999999999ULL, "1.0 TB");
}

static void
test_fit (void)
{
  GPtrArray *disks = md_disks_parse (LIST);
  MdDisk    *a = md_disks_find (disks, "/dev/sda");
  guint64    end = md_disk_end (a);

  g_assert_cmpuint (end, ==, 537919488ULL + 31 * GB);
  g_assert_cmpint (md_fit (a, 300 * GB), ==, MD_FIT_YES);
  g_assert_cmpint (md_fit (a, 250 * GB), ==, MD_FIT_YES);
  g_assert_cmpint (md_fit (a, 50 * GB), ==, MD_FIT_PARTITIONS);
  /* 16 GB in use in 31: with that partition made smaller it would fit */
  g_assert_cmpint (md_fit (a, 20 * GB), ==, MD_FIT_SHRINK);
  g_assert_cmpint (md_fit (a, 17 * GB), ==, MD_FIT_NO);
  /* what is in use, a tenth more, and the EFI partition as it is */
  g_assert_cmpuint (md_disk_least (a), ==,
                    (17600000000ULL + 1048575) / 1048576 * 1048576 + 1048576 + 536870912 + 33 * 512);
  /* A GPT keeps its copy at the end: room for it too. */
  g_assert_cmpint (md_fit (a, end), ==, MD_FIT_SHRINK);
  g_assert_cmpint (md_fit (a, end + 33 * 512), ==, MD_FIT_PARTITIONS);
  /* A disk with nothing on it, smaller target: nothing says it fits. */
  g_assert_cmpint (md_fit (md_disks_find (disks, "/dev/sdc"), 1 * GB), ==, MD_FIT_NO);
  g_ptr_array_unref (disks);
}

static void
test_plan (void)
{
  MdPlan *plan = md_plan_parse ("plan\tfit\n"
                                "part\t1\t1048576\t536870912\t536870912\tkept\n"
                                "part\t2\t537919488\t20000000000\t31000000000\tshrunk\n");

  g_assert_nonnull (plan);
  g_assert_cmpint (plan->kind, ==, MD_PLAN_FIT);
  g_assert_cmpuint (plan->parts->len, ==, 2);
  g_assert_false (md_plan_part (plan, 1)->shrunk);
  g_assert_true (md_plan_part (plan, 2)->shrunk);
  g_assert_cmpuint (md_plan_part (plan, 2)->start, ==, 537919488ULL);
  g_assert_cmpuint (md_plan_part (plan, 2)->size, ==, 20000000000ULL);
  g_assert_cmpuint (md_plan_part (plan, 2)->was, ==, 31000000000ULL);
  g_assert_null (md_plan_part (plan, 3));
  md_plan_free (plan);

  plan = md_plan_parse ("plan\tas-it-is\n");
  g_assert_cmpint (plan->kind, ==, MD_PLAN_AS_IT_IS);
  md_plan_free (plan);
  plan = md_plan_parse ("plan\tno\t/dev/sdb is too small: it needs 40GB.\n");
  g_assert_cmpint (plan->kind, ==, MD_PLAN_NO);
  g_assert_cmpstr (plan->reason, ==, "/dev/sdb is too small: it needs 40GB.");
  md_plan_free (plan);
  /* what is not a plan: an older tool that does not know the question, a
   * plan to lay out again that names no partition */
  g_assert_null (md_plan_parse ("Unknown option: --plan\n"));
  g_assert_null (md_plan_parse (""));
  g_assert_null (md_plan_parse ("plan\tfit\n"));
  g_assert_null (md_plan_part (NULL, 1));
}

/* A partition with no filesystem is told for what its table says it is; one
 * that should hold files, for what it is: nothing found. And what is shown
 * when the mouse stays on a disk or on a partition. */
static void
test_about (void)
{
  static const gchar WINDOWS[] =
      "disk\t/dev/sdb\t50000000000\t512\tgpt\tno\t0\t0\tusb\tSER2\tZefiro SSD 50\n"
      "part\t/dev/sdb1\t/dev/sdb\t1\t1048576\t100000000\tvfat\t30000000\t/boot/efi\tEFI System\t-\n"
      "part\t/dev/sdb2\t/dev/sdb\t2\t105906176\t16777216\t-\t-\t-\tMicrosoft reserved\t-\tMicrosoft reserved partition\n"
      "part\t/dev/sdb3\t/dev/sdb\t3\t122683392\t30000000000\tntfs\t22000000000\t-\tMicrosoft basic data\tDati\n"
      "part\t/dev/sdb4\t/dev/sdb\t4\t30122683392\t1048576\t-\t-\t-\tBIOS boot\t-\n"
      "part\t/dev/sdb5\t/dev/sdb\t5\t30123731968\t1000000000\t-\t-\t-\tLinux filesystem\t-\n"
      "part\t/dev/sdb6\t/dev/sdb\t6\t31123731968\t1000000000\text4\t5000000\t-\tLinux extended boot\t-\n";
  GPtrArray   *disks = md_disks_parse (WINDOWS);
  MdDisk      *disk = g_ptr_array_index (disks, 0);
  const gchar *about = NULL;
  gchar       *text;

  g_assert_cmpuint (disk->partitions->len, ==, 6);
  g_assert_cmpstr (md_partition_role (g_ptr_array_index (disk->partitions, 1), &about), ==, "MSR");
  g_assert_nonnull (strstr (about, "Reserved by Windows"));
  g_assert_cmpstr (md_partition_role (g_ptr_array_index (disk->partitions, 3), NULL), ==, "BIOS boot");
  /* a kind that holds files says nothing of what is in it */
  g_assert_null (md_partition_role (g_ptr_array_index (disk->partitions, 2), &about));
  g_assert_null (about);
  g_assert_null (md_partition_role (g_ptr_array_index (disk->partitions, 4), NULL));
  /* "extended boot" is not the extended partition of an MBR */
  g_assert_null (md_partition_role (g_ptr_array_index (disk->partitions, 5), NULL));
  g_assert_null (md_partition_role (NULL, NULL));

  text = md_disk_view_about_partition (disk, g_ptr_array_index (disk->partitions, 1));
  g_assert_true (g_str_has_prefix (text, "/dev/sdb2  —  MSR"));
  g_assert_nonnull (strstr (text, "Type in the table: Microsoft reserved"));
  g_assert_nonnull (strstr (text, "Name in the table: Microsoft reserved partition"));
  g_assert_nonnull (strstr (text, "Exact size: 16777216 bytes"));
  g_assert_nonnull (strstr (text, "Begins at: 101 MiB"));
  g_assert_nonnull (strstr (text, "Number: 2"));
  g_assert_nonnull (strstr (text, "It is empty, and it is as it should be."));
  g_assert_null (strstr (text, "?"));
  g_free (text);
  text = md_disk_view_about_partition (disk, g_ptr_array_index (disk->partitions, 0));
  g_assert_true (g_str_has_prefix (text, "/dev/sdb1  —  vfat"));
  g_assert_nonnull (strstr (text, "100 MB, 30 MB in use (30%), 70 MB free"));
  g_assert_nonnull (strstr (text, "Mounted on: /boot/efi"));
  /* it has its filesystem: nothing to explain */
  g_assert_null (strstr (text, "EFI system partition:"));
  g_free (text);
  /* an ntfs called "Microsoft basic data" is as it should be: nothing to say */
  text = md_disk_view_about_partition (disk, g_ptr_array_index (disk->partitions, 2));
  g_assert_null (strstr (text, "Nothing is wrong"));
  g_free (text);
  text = md_disk_view_about_partition (disk, g_ptr_array_index (disk->partitions, 4));
  g_assert_true (g_str_has_prefix (text, "/dev/sdb5  —  no filesystem"));
  g_assert_nonnull (strstr (text, "No filesystem was found in it"));
  g_free (text);

  /* the list as it comes: which disk, which partition is looked at */
  text = md_reading_text ("reading\t/dev/sdb3\tntfs");
  g_assert_cmpstr (text, ==, "Reading /dev/sdb3 (ntfs)…");
  g_free (text);
  text = md_reading_text ("reading\t/dev/sdb2\t-");
  g_assert_cmpstr (text, ==, "Reading /dev/sdb2…");
  g_free (text);
  text = md_reading_text ("disk\t/dev/sdb\t50000000000\t512\tgpt");
  g_assert_cmpstr (text, ==, "Reading /dev/sdb…");
  g_free (text);
  text = md_reading_text ("reading\t/dev/sdb\tdisk");
  g_assert_cmpstr (text, ==, "Reading /dev/sdb…");
  g_free (text);
  g_assert_null (md_reading_text ("part\t/dev/sdb3\t/dev/sdb\t3"));
  g_assert_null (md_reading_text ("a line of something else"));

  text = md_disk_view_about_disk (disk);
  g_assert_true (g_str_has_prefix (text, "Zefiro SSD 50  —  50 GB"));
  g_assert_nonnull (strstr (text, "Device: /dev/sdb"));
  g_assert_nonnull (strstr (text, "Connection: USB"));
  g_assert_nonnull (strstr (text, "Partition table: GPT"));
  g_assert_nonnull (strstr (text, "Exact size: 50000000000 bytes"));
  g_assert_nonnull (strstr (text, "Sector: 512 bytes"));
  g_assert_nonnull (strstr (text, "Serial number: SER2"));
  g_assert_nonnull (strstr (text, "Partitions: 6"));
  g_assert_nonnull (strstr (text, "Not in a partition: "));
  g_assert_null (strstr (text, "running system"));
  g_free (text);
  g_ptr_array_unref (disks);

  /* a filesystem of Linux in a partition the table calls of Windows */
  disks = md_disks_parse ("disk\t/dev/sda\t50000000000\t512\tgpt\tno\t0\t0\tsata\tS\tM\n"
                          "part\t/dev/sda1\t/dev/sda\t1\t1048576\t1000000000\text4\t5000000\t/\tMicrosoft basic data\t-\tBasic data partition\n");
  disk = g_ptr_array_index (disks, 0);
  text = md_disk_view_about_partition (disk, g_ptr_array_index (disk->partitions, 0));
  g_assert_nonnull (strstr (text, "Type in the table: Microsoft basic data"));
  g_assert_nonnull (strstr (text, "Nothing is wrong"));
  g_free (text);
  g_ptr_array_unref (disks);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/model/parse", test_parse);
  g_test_add_func ("/model/used-unknown", test_used_unknown);
  g_test_add_func ("/model/segments", test_segments);
  g_test_add_func ("/model/size", test_size);
  g_test_add_func ("/model/fit", test_fit);
  g_test_add_func ("/model/plan", test_plan);
  g_test_add_func ("/model/about", test_about);
  return g_test_run ();
}
