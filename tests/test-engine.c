/* test-engine.c - what is asked to the tool, what is read of its answers,
 * and a whole run with a tool that only talks (tests/fake-tool.sh). */
#include <string.h>
#include <unistd.h>

#include "engine.h"
#include "model.h"

static void
arguments_are (MdJob *job, const gchar *expected)
{
  gchar **argv = md_job_arguments (job);
  gchar  *joined = g_strjoinv (" ", argv);

  g_assert_cmpstr (joined, ==, expected);
  g_free (joined);
  g_strfreev (argv);
}

static void
test_arguments (void)
{
  MdJob *job = md_job_new (MD_DISK_TO_DISK);

  job->source = g_strdup ("/dev/sda");
  job->target = g_strdup ("/dev/sdb");
  /* what does not belong to the operation is not passed */
  job->image = g_strdup ("/x.qcow2");
  arguments_are (job, "--batch disk-to-disk --source /dev/sda --target /dev/sdb");
  job->keep_ids = TRUE;
  md_job_approve (job, "abc");
  md_job_approve (job, "def");
  arguments_are (job, "--batch disk-to-disk --source /dev/sda --target /dev/sdb "
                      "--keep-ids --approve abc --approve def");
  md_job_free (job);

  job = md_job_new (MD_DISK_TO_IMAGE);
  job->source = g_strdup ("/dev/sda");
  job->dir = g_strdup ("/mnt/x");
  job->name = g_strdup ("a.vhd");
  job->format = g_strdup ("vpc");
  job->full = TRUE;
  arguments_are (job, "--batch disk-to-image --source /dev/sda --dir /mnt/x "
                      "--name a.vhd --format vpc --full");
  md_job_free (job);

  job = md_job_new (MD_PARTITION_TO_IMAGE);
  job->source = g_strdup ("/dev/sda2");
  job->dir = g_strdup ("/mnt/x");
  job->name = g_strdup ("a.vhd");
  job->format = g_strdup ("vpc");
  arguments_are (job, "--batch partition-to-image --source /dev/sda2 --dir /mnt/x "
                      "--name a.vhd --format vpc");
  md_job_free (job);

  job = md_job_new (MD_IMAGE_TO_DISK);
  job->image = g_strdup ("/mnt/a.vhd");
  job->target = g_strdup ("/dev/sdb");
  job->full = TRUE;
  arguments_are (job, "--batch image-to-disk --image /mnt/a.vhd --target /dev/sdb");
  md_job_free (job);

  job = md_job_new (MD_IMAGE_TO_IMAGE);
  job->image = g_strdup ("/mnt/a.vhd");
  job->dir = g_strdup ("/mnt");
  job->name = g_strdup ("b.qcow2");
  job->format = g_strdup ("qcow2");
  arguments_are (job, "--batch image-to-image --image /mnt/a.vhd --dir /mnt "
                      "--name b.qcow2 --format qcow2");
  md_job_free (job);

  job = md_job_new (MD_PARTITION);
  job->source = g_strdup ("/dev/sda2");
  job->target = g_strdup ("/dev/sdb");
  /* where and how large are left to the tool, unless they are told */
  arguments_are (job, "--batch partition --source /dev/sda2 --target /dev/sdb");
  job->at = 0;
  arguments_are (job, "--batch partition --source /dev/sda2 --target /dev/sdb --at 0");
  job->at = 250000000000;
  job->grow = TRUE;
  job->keep_ids = TRUE;
  arguments_are (job, "--batch partition --source /dev/sda2 --target /dev/sdb "
                      "--at 250000000000 --size max --keep-ids");
  md_job_free (job);

  job = md_job_new (MD_NEW_PARTITION);
  job->target = g_strdup ("/dev/sdb");
  job->fs = g_strdup ("ntfs");
  job->label = g_strdup ("");
  arguments_are (job, "--batch new-partition --target /dev/sdb --fs ntfs");
  job->at = 1048576;
  job->size = 2000000000;
  g_free (job->label);
  job->label = g_strdup ("My data");
  {
    gchar **args = md_job_arguments (job);

    g_assert_cmpuint (g_strv_length (args), ==, 12);
    g_assert_cmpstr (args[5], ==, "1048576");
    g_assert_cmpstr (args[7], ==, "2000000000");
    /* one argument, with its space */
    g_assert_cmpstr (args[11], ==, "My data");
    g_strfreev (args);
  }
  md_job_free (job);

  job = md_job_new (MD_DELETE_PARTITION);
  job->source = g_strdup ("/dev/sdb3");
  job->target = g_strdup ("/dev/sdb");
  arguments_are (job, "--batch delete-partition --source /dev/sdb3");
  md_job_free (job);

  job = md_job_new (MD_EDIT_PARTITION);
  job->source = g_strdup ("/dev/sdb3");
  /* what is not told is not passed; told empty, it is: it takes the label away */
  job->part_name = g_strdup ("data");
  arguments_are (job, "--batch edit-partition --source /dev/sdb3 --part-name data");
  job->label = g_strdup ("");
  {
    gchar **args = md_job_arguments (job);

    g_assert_cmpuint (g_strv_length (args), ==, 8);
    g_assert_cmpstr (args[4], ==, "--label");
    g_assert_cmpstr (args[5], ==, "");
    g_strfreev (args);
  }
  md_job_free (job);
  md_job_free (NULL);
}

static void
test_events (void)
{
  MdEvent e;

  g_assert_true (md_event_parse ("@@\tmessage\tSuccess\tDone.\\n\\nAll good", &e));
  g_assert_cmpint (e.kind, ==, MD_EVENT_MESSAGE);
  g_assert_cmpstr (e.title, ==, "Success");
  g_assert_cmpstr (e.text, ==, "Done.\n\nAll good");
  md_event_clear (&e);

  g_assert_true (md_event_parse ("@@\tconfirm\tTOK\tSure?\tAll of /dev/sdb is lost", &e));
  g_assert_cmpint (e.kind, ==, MD_EVENT_CONFIRM);
  g_assert_cmpstr (e.token, ==, "TOK");
  g_assert_cmpstr (e.title, ==, "Sure?");
  g_assert_cmpstr (e.text, ==, "All of /dev/sdb is lost");
  md_event_clear (&e);
  /* a tab in what is asked does not hide what comes after it */
  g_assert_true (md_event_parse ("@@\tconfirm\tTOK\tSure?\tThe disk\tnamed so\tis lost", &e));
  g_assert_cmpstr (e.text, ==, "The disk\tnamed so\tis lost");
  md_event_clear (&e);

  g_assert_true (md_event_parse ("@@\tpid\t4242", &e));
  g_assert_cmpint (e.kind, ==, MD_EVENT_PID);
  g_assert_cmpint (e.pid, ==, 4242);
  md_event_clear (&e);

  g_assert_false (md_event_parse ("@@\tpid\t1", &e));
  g_assert_false (md_event_parse ("@@\tpid\tx", &e));
  g_assert_false (md_event_parse ("@@\tconfirm\t\tSure?\ttext", &e));
  g_assert_false (md_event_parse ("@@\tconfirm\tTOK\tSure?", &e));
  g_assert_false (md_event_parse ("@@\tunknown\ta\tb", &e));
  g_assert_false (md_event_parse ("@@ message", &e));
  g_assert_false (md_event_parse ("a line", &e));
  g_assert_false (md_event_parse ("", &e));
  g_assert_false (md_event_parse (NULL, &e));
}

static void
progress_is (const gchar *line, gdouble expected)
{
  gdouble got = md_progress_of (line);

  if (expected < 0)
    g_assert_cmpfloat (got, <, 0);
  else
    g_assert_cmpfloat_with_epsilon (got, expected, 0.0001);
}

static void
test_progress (void)
{
  progress_is ("    (88.03/100%)", 0.8803);
  progress_is ("    (100.00/100%)", 1.0);
  progress_is ("    (0.00/100%)", 0.0);
  progress_is ("12.3GiB 0:01:22 [ 150MiB/s] [=====>      ] 47% ETA 0:01:31", 0.47);
  progress_is ("Elapsed: 00:00:05, Remaining: 00:00:10, Completed:  33.31%,   1.2GB/min,", 0.3331);
  progress_is ("current block:  100, total block:  200, Complete: 100.00%", 1.0);
  progress_is ("Converting from vpc to vmdk", -1);
  progress_is ("fully 100% sure", 1.0);
  progress_is ("% alone", -1);
  progress_is ("250% of nothing", -1);
  progress_is ("", -1);
}

/* ---- a whole run -------------------------------------------------------- */

typedef struct {
  GMainLoop *loop;
  GString   *lines;
  gdouble    last, highest;
  guint      steps, messages;
  gchar     *token, *title, *text;
  gint       status;
  gboolean   stop_at_half, stop_at_once;
  MdRun     *run;
} Seen;

static void
seen_line (const gchar *line, gpointer data)
{
  g_string_append_printf (((Seen *) data)->lines, "%s\n", line);
}

static void
seen_progress (gdouble fraction, gpointer data)
{
  Seen *seen = data;

  seen->steps++;
  seen->last = fraction;
  seen->highest = MAX (seen->highest, fraction);
  if (seen->stop_at_half && fraction >= 0.2)
    {
      seen->stop_at_half = FALSE;
      md_run_stop (seen->run);
    }
}

static void
seen_event (const MdEvent *event, gpointer data)
{
  Seen *seen = data;

  if (event->kind == MD_EVENT_CONFIRM)
    {
      g_free (seen->token);
      seen->token = g_strdup (event->token);
    }
  else
    seen->messages++;
  g_free (seen->title);
  g_free (seen->text);
  seen->title = g_strdup (event->title);
  seen->text = g_strdup (event->text);
}

static void
seen_done (gint status, gpointer data)
{
  Seen *seen = data;

  seen->status = status;
  g_main_loop_quit (seen->loop);
}

static gboolean
too_long (gpointer data)
{
  g_error ("the tool did not end in time");
  return G_SOURCE_REMOVE;
}

static void
run (MdJob *job, Seen *seen)
{
  static const MdRunCallbacks callbacks = { seen_line, seen_progress,
                                            seen_event, seen_done };
  gchar **arguments = md_job_arguments (job);
  GError *error = NULL;
  guint   guard = g_timeout_add_seconds (60, too_long, NULL);
  gboolean stop = seen->stop_at_half, at_once = seen->stop_at_once;

  g_free (seen->title);
  g_free (seen->text);
  if (seen->lines != NULL)
    g_string_free (seen->lines, TRUE);
  memset (seen, 0, sizeof *seen);
  seen->stop_at_half = stop;
  seen->status = -1;
  seen->last = -1;
  seen->lines = g_string_new (NULL);
  seen->loop = g_main_loop_new (NULL, FALSE);
  seen->run = md_run_start (arguments, &callbacks, seen, &error);
  g_assert_no_error (error);
  g_assert_nonnull (seen->run);
  if (at_once)
    md_run_stop (seen->run);
  g_main_loop_run (seen->loop);
  g_source_remove (guard);
  g_assert_nonnull (strstr (md_run_output (seen->run), "@@\tpid\t"));
  md_run_free (seen->run);
  seen->run = NULL;
  g_main_loop_unref (seen->loop);
  g_strfreev (arguments);
}

static void
test_run (void)
{
  Seen   seen = { 0 };
  MdJob *job = md_job_new (MD_DISK_TO_DISK);
  gchar *token;

  job->source = g_strdup ("/dev/sda");
  job->target = g_strdup ("/dev/sdb");
  job->keep_ids = TRUE;

  /* The first time it asks, and writes nothing. */
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 3);
  g_assert_nonnull (seen.token);
  g_assert_cmpstr (seen.title, ==, "Final Confirmation");
  g_assert_nonnull (strstr (seen.text, "EVERYTHING on /dev/sdb will be destroyed.\n\nSource"));
  g_assert_cmpuint (seen.steps, ==, 0);
  token = g_strdup (seen.token);

  /* A yes to another question is no yes. */
  md_job_approve (job, "something-else");
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 3);
  g_assert_cmpuint (seen.steps, ==, 0);

  /* With its yes it goes to the end, and says how far it is on the way. */
  md_job_approve (job, token);
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 0);
  g_assert_cmpuint (seen.steps, ==, 50);
  g_assert_cmpfloat_with_epsilon (seen.last, 1.0, 0.0001);
  g_assert_cmpstr (seen.title, ==, "Success");
  g_assert_nonnull (strstr (seen.lines->str, "Cloning /dev/sda to /dev/sdb...\n"));
  g_assert_null (strstr (seen.lines->str, "@@"));
  g_assert_null (seen.token);

  /* The yes was for that disk: another target asks again. */
  g_free (job->target);
  job->target = g_strdup ("/dev/sdd");
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 3);
  g_assert_cmpstr (seen.token, !=, token);
  g_free (seen.token);
  seen.token = NULL;

  /* What does not fit is refused, with the words of the tool. */
  g_free (job->target);
  job->target = g_strdup ("/dev/sdc");
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 1);
  g_assert_cmpuint (seen.messages, ==, 2);
  g_assert_cmpuint (seen.steps, ==, 0);

  g_free (token);
  g_free (seen.title);
  g_free (seen.text);
  g_string_free (seen.lines, TRUE);
  md_job_free (job);
}

static void
test_stop (void)
{
  Seen   seen = { 0 };
  MdJob *job = md_job_new (MD_DISK_TO_IMAGE);

  job->source = g_strdup ("/dev/sda");
  job->dir = g_strdup (g_get_tmp_dir ());
  job->name = g_strdup ("x.qcow2");
  job->format = g_strdup ("qcow2");
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 3);
  md_job_approve (job, seen.token);

  g_setenv ("FAKE_SPEED", "0.2", TRUE);
  seen.stop_at_half = TRUE;
  run (job, &seen);
  g_assert_cmpint (seen.status, ==, 1);
  g_assert_cmpfloat (seen.highest, <, 0.9);
  g_assert_cmpstr (seen.title, ==, "Stopped");

  /* Told to stop before it has said who it is: it stops all the same. */
  g_setenv ("FAKE_BEFORE_PID", "0.5", TRUE);
  seen.stop_at_once = TRUE;
  run (job, &seen);
  g_unsetenv ("FAKE_BEFORE_PID");
  g_unsetenv ("FAKE_SPEED");
  g_assert_cmpint (seen.status, ==, 1);
  g_assert_cmpfloat (seen.highest, <, 0.5);
  g_assert_cmpstr (seen.title, ==, "Stopped");

  g_free (seen.token);
  g_free (seen.title);
  g_free (seen.text);
  g_string_free (seen.lines, TRUE);
  md_job_free (job);
}

static void
test_list (void)
{
  GError    *error = NULL;
  gchar     *text = md_list_disks (&error);
  GPtrArray *disks;

  g_assert_no_error (error);
  disks = md_disks_parse (text);
  g_assert_cmpuint (disks->len, ==, 5);
  g_assert_true (md_disks_find (disks, "/dev/nvme0n1")->system);
  g_assert_cmpuint (md_disks_find (disks, "/dev/sdb")->partitions->len, ==, 3);
  g_ptr_array_unref (disks);
  g_free (text);

  g_setenv ("FAKE_FAIL", "list", TRUE);
  text = md_list_disks (&error);
  g_assert_null (text);
  g_assert_nonnull (error);
  g_clear_error (&error);
  g_unsetenv ("FAKE_FAIL");
}

static void
test_command (void)
{
  gchar  *arguments[] = { "--list", NULL };
  gchar **argv = md_command (arguments);

  /* The tool of the tests is run as it is: nothing asks for a password. */
  g_assert_cmpuint (g_strv_length (argv), ==, 2);
  g_assert_cmpstr (argv[0], ==, g_getenv ("FAKE_TOOL"));
  g_assert_cmpstr (argv[1], ==, "--list");
  g_strfreev (argv);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_assert_nonnull (g_getenv ("FAKE_TOOL"));
  g_setenv ("MANZOLO_DISKS_HELPER", g_getenv ("FAKE_TOOL"), TRUE);
  {
    gchar *self = g_strdup_printf ("%d", (gint) getpid ());

    g_setenv ("FAKE_PARENT", self, TRUE);
    g_free (self);
  }
  g_test_add_func ("/engine/arguments", test_arguments);
  g_test_add_func ("/engine/events", test_events);
  g_test_add_func ("/engine/progress", test_progress);
  g_test_add_func ("/engine/command", test_command);
  g_test_add_func ("/engine/list", test_list);
  g_test_add_func ("/engine/run", test_run);
  g_test_add_func ("/engine/stop", test_stop);
  return g_test_run ();
}
