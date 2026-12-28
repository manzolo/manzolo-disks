/* engine.c - see engine.h. */
#include "engine.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TOOL "manzolo-disk-clone"

MdJob *
md_job_new (MdOperation operation)
{
  MdJob *job = g_new0 (MdJob, 1);

  job->operation = operation;
  job->at = -1;
  job->size = -1;
  job->tokens = g_ptr_array_new_with_free_func (g_free);
  return job;
}

void
md_job_free (MdJob *job)
{
  if (job == NULL)
    return;
  g_free (job->source);
  g_free (job->target);
  g_free (job->image);
  g_free (job->dir);
  g_free (job->name);
  g_free (job->format);
  g_free (job->fs);
  g_free (job->label);
  g_free (job->part_name);
  g_ptr_array_unref (job->tokens);
  g_free (job);
}

void
md_job_approve (MdJob *job, const gchar *token)
{
  g_ptr_array_add (job->tokens, g_strdup (token));
}

static void
add (GPtrArray *args, const gchar *option, const gchar *value)
{
  if (value == NULL)
    return;
  g_ptr_array_add (args, g_strdup (option));
  g_ptr_array_add (args, g_strdup (value));
}

gchar **
md_job_arguments (const MdJob *job)
{
  static const gchar *names[] = { "disk-to-disk", "disk-to-image",
                                  "image-to-disk", "image-to-image",
                                  "partition", "new-partition",
                                  "delete-partition", "edit-partition",
                                  "partition-to-image" };
  GPtrArray *args = g_ptr_array_new ();
  guint      i;

  add (args, "--batch", names[job->operation]);
  switch (job->operation)
    {
    case MD_DISK_TO_DISK:
      add (args, "--source", job->source);
      add (args, "--target", job->target);
      if (job->keep_ids)
        g_ptr_array_add (args, g_strdup ("--keep-ids"));
      break;
    case MD_DISK_TO_IMAGE:
    case MD_PARTITION_TO_IMAGE:
      add (args, "--source", job->source);
      add (args, "--dir", job->dir);
      add (args, "--name", job->name);
      add (args, "--format", job->format);
      if (job->full)
        g_ptr_array_add (args, g_strdup ("--full"));
      break;
    case MD_IMAGE_TO_DISK:
      add (args, "--image", job->image);
      add (args, "--target", job->target);
      break;
    case MD_IMAGE_TO_IMAGE:
      add (args, "--image", job->image);
      add (args, "--dir", job->dir);
      add (args, "--name", job->name);
      add (args, "--format", job->format);
      break;
    case MD_PARTITION:
      add (args, "--source", job->source);
      add (args, "--target", job->target);
      if (job->at >= 0)
        {
          gchar *at = g_strdup_printf ("%" G_GINT64_FORMAT, job->at);

          add (args, "--at", at);
          g_free (at);
        }
      if (job->grow)
        add (args, "--size", "max");
      if (job->keep_ids)
        g_ptr_array_add (args, g_strdup ("--keep-ids"));
      break;
    case MD_NEW_PARTITION:
      add (args, "--target", job->target);
      if (job->at >= 0)
        {
          gchar *at = g_strdup_printf ("%" G_GINT64_FORMAT, job->at);

          add (args, "--at", at);
          g_free (at);
        }
      if (job->size >= 0)
        {
          gchar *size = g_strdup_printf ("%" G_GINT64_FORMAT, job->size);

          add (args, "--size", size);
          g_free (size);
        }
      add (args, "--fs", job->fs);
      if (job->label != NULL && job->label[0] != '\0')
        add (args, "--label", job->label);
      break;
    case MD_DELETE_PARTITION:
      add (args, "--source", job->source);
      break;
    case MD_EDIT_PARTITION:
      add (args, "--source", job->source);
      add (args, "--label", job->label);
      add (args, "--part-name", job->part_name);
      break;
    }
  for (i = 0; i < job->tokens->len; i++)
    add (args, "--approve", g_ptr_array_index (job->tokens, i));
  g_ptr_array_add (args, NULL);
  return (gchar **) g_ptr_array_free (args, FALSE);
}

/* "\n" as two characters, in the lines of the tool, is a new line. */
static gchar *
with_new_lines (const gchar *text)
{
  GString *out = g_string_new (NULL);

  for (; *text != '\0'; text++)
    if (text[0] == '\\' && text[1] == 'n')
      {
        g_string_append_c (out, '\n');
        text++;
      }
    else
      g_string_append_c (out, *text);
  return g_string_free (out, FALSE);
}

gboolean
md_event_parse (const gchar *line, MdEvent *event)
{
  gchar  **f;
  guint    n;
  gboolean known = TRUE;

  memset (event, 0, sizeof *event);
  if (line == NULL || !g_str_has_prefix (line, "@@\t"))
    return FALSE;
  f = g_strsplit (line, "\t", -1);
  n = g_strv_length (f);
  if (n >= 4 && strcmp (f[1], "message") == 0)
    {
      event->kind = MD_EVENT_MESSAGE;
      event->title = g_strdup (f[2]);
      event->text = with_new_lines (f[3]);
    }
  else if (n >= 5 && strcmp (f[1], "confirm") == 0 && *f[2] != '\0')
    {
      event->kind = MD_EVENT_CONFIRM;
      event->token = g_strdup (f[2]);
      event->title = g_strdup (f[3]);
      /* a tab in the text is text: what is asked is shown whole */
      {
        gchar *whole = g_strjoinv ("\t", f + 4);

        event->text = with_new_lines (whole);
        g_free (whole);
      }
    }
  else if (n >= 3 && strcmp (f[1], "pid") == 0 && atoi (f[2]) > 1)
    {
      event->kind = MD_EVENT_PID;
      event->pid = atoi (f[2]);
    }
  else
    known = FALSE;
  g_strfreev (f);
  return known;
}

void
md_event_clear (MdEvent *event)
{
  g_free (event->token);
  g_free (event->title);
  g_free (event->text);
  memset (event, 0, sizeof *event);
}

gdouble
md_progress_of (const gchar *line)
{
  const gchar *percent;
  gdouble      found = -1;

  /* The last "NN%" or "NN.NN%" of the line: "(88.03/100%)" of qemu-img
   * has its number before the slash. */
  for (percent = line; (percent = strchr (percent, '%')) != NULL; percent++)
    {
      const gchar *start = percent;
      gdouble      value;

      if (start > line && start[-1] == '0' && start - line >= 4 &&
          strncmp (start - 4, "/100", 4) == 0)
        start -= 4;
      while (start > line && (g_ascii_isdigit (start[-1]) || start[-1] == '.' ||
                              start[-1] == ','))
        start--;
      if (start == percent || !g_ascii_isdigit (*start))
        continue;
      value = g_ascii_strtod (start, NULL);
      if (value >= 0 && value <= 100)
        found = value / 100.0;
    }
  return found;
}

static gboolean
sudo_asks_nothing (void)
{
  static gint known = -1;

  if (known < 0)
    {
      gchar *argv[] = { "sudo", "-n", "true", NULL };
      gint   status = 1;

      known = g_spawn_sync (NULL, argv, NULL,
                            G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                            G_SPAWN_STDERR_TO_DEV_NULL,
                            NULL, NULL, NULL, NULL, &status, NULL) &&
              status == 0;
    }
  return known;
}

gchar **
md_command (gchar **arguments)
{
  const gchar *helper = g_getenv ("MANZOLO_DISKS_HELPER");
  GPtrArray   *argv = g_ptr_array_new ();
  gchar       *tool = NULL;
  gchar      **a;

  if (helper != NULL && *helper != '\0')
    g_ptr_array_add (argv, g_strdup (helper));
  else
    {
      tool = g_find_program_in_path (TOOL);
      if (tool == NULL)
        {
          g_ptr_array_unref (argv);
          return NULL;
        }
      if (geteuid () != 0)
        {
          if (sudo_asks_nothing ())
            {
              g_ptr_array_add (argv, g_strdup ("sudo"));
              g_ptr_array_add (argv, g_strdup ("-n"));
            }
          else
            g_ptr_array_add (argv, g_strdup ("pkexec"));
        }
      g_ptr_array_add (argv, tool);
    }
  for (a = arguments; a != NULL && *a != NULL; a++)
    g_ptr_array_add (argv, g_strdup (*a));
  g_ptr_array_add (argv, NULL);
  return (gchar **) g_ptr_array_free (argv, FALSE);
}

struct _MdRun {
  GSubprocess   *process;
  GInputStream  *stream;
  GCancellable  *cancellable;
  MdRunCallbacks callbacks;
  gpointer       data;
  GString       *pending;     /* a line not ended yet */
  GString       *output;
  gchar          buffer[4096];
  gint           pid;         /* of the tool, as it tells it */
  gboolean       freed, ended, stopping;
};

static void read_more (MdRun *run);

/* /sys, or the folder a test has put in its place. */
const gchar *
md_sys_root (void)
{
  const gchar *root = g_getenv ("MANZOLO_DISKS_SYS");

  return root != NULL && root[0] != '\0' ? root : "/sys";
}

/* The tool runs as root: only root can tell it to stop. A child of ours, not
 * one that g_spawn_async leaves alone: pkexec refuses who has no parent. */
static void
send_stop (MdRun *run)
{
  gchar       *pid = g_strdup_printf ("%d", run->pid);
  gchar       *arguments[] = { "--stop", pid, NULL };
  gchar      **argv = md_command (arguments);
  GSubprocess *process;

  if (argv != NULL)
    {
      process = g_subprocess_newv ((const gchar * const *) argv,
                                   G_SUBPROCESS_FLAGS_STDOUT_SILENCE |
                                   G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
      g_clear_object (&process);   /* GLib still waits for it */
    }
  g_strfreev (argv);
  g_free (pid);
}

static void
take_line (MdRun *run, const gchar *line)
{
  MdEvent event;
  gdouble fraction;

  if (*line == '\0')
    return;
  if (md_event_parse (line, &event))
    {
      if (event.kind == MD_EVENT_PID)
        {
          run->pid = event.pid;
          if (run->stopping)
            send_stop (run);
        }
      else if (run->callbacks.event != NULL)
        run->callbacks.event (&event, run->data);
      md_event_clear (&event);
      return;
    }
  fraction = md_progress_of (line);
  if (fraction >= 0 && run->callbacks.progress != NULL)
    run->callbacks.progress (fraction, run->data);
  if (run->callbacks.line != NULL)
    run->callbacks.line (line, run->data);
}

static void
waited (GObject *source, GAsyncResult *result, gpointer user_data)
{
  MdRun *run = user_data;
  gint   status = 1;

  if (g_subprocess_wait_finish (run->process, result, NULL) &&
      g_subprocess_get_if_exited (run->process))
    status = g_subprocess_get_exit_status (run->process);
  run->ended = TRUE;
  if (run->freed)
    {
      md_run_free (run);
      return;
    }
  if (run->callbacks.done != NULL)
    run->callbacks.done (status, run->data);
}

static void
was_read (GObject *source, GAsyncResult *result, gpointer user_data)
{
  MdRun *run = user_data;
  gssize n = g_input_stream_read_finish (G_INPUT_STREAM (source), result, NULL);
  gssize i;

  if (n <= 0)
    {
      if (run->pending->len > 0 && !run->freed)
        take_line (run, run->pending->str);
      g_string_truncate (run->pending, 0);
      g_subprocess_wait_async (run->process, NULL, waited, run);
      return;
    }
  if (run->output->len < 4 * 1024 * 1024)
    g_string_append_len (run->output, run->buffer, n);
  for (i = 0; i < n && !run->freed; i++)
    {
      gchar c = run->buffer[i];

      /* pv and qemu-img write over the same line with a return, e2image
       * goes back over it with backspaces: they end one too. */
      if (c == '\n' || c == '\r' || c == '\b')
        {
          take_line (run, run->pending->str);
          g_string_truncate (run->pending, 0);
        }
      else if (run->pending->len < 64 * 1024)   /* a line has an end */
        g_string_append_c (run->pending, c);
    }
  read_more (run);
}

static void
read_more (MdRun *run)
{
  g_input_stream_read_async (run->stream, run->buffer, sizeof run->buffer,
                             G_PRIORITY_DEFAULT, NULL, was_read, run);
}

MdRun *
md_run_start (gchar **arguments, const MdRunCallbacks *callbacks,
              gpointer data, GError **error)
{
  gchar      **argv = md_command (arguments);
  GSubprocess *process;
  MdRun       *run;

  if (argv == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "%s is not installed", TOOL);
      return NULL;
    }
  process = g_subprocess_newv ((const gchar * const *) argv,
                               G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                               G_SUBPROCESS_FLAGS_STDERR_MERGE, error);
  g_strfreev (argv);
  if (process == NULL)
    return NULL;

  run = g_new0 (MdRun, 1);
  run->process = process;
  run->stream = g_subprocess_get_stdout_pipe (process);
  run->callbacks = *callbacks;
  run->data = data;
  run->pending = g_string_new (NULL);
  run->output = g_string_new (NULL);
  read_more (run);
  return run;
}

void
md_run_stop (MdRun *run)
{
  if (run == NULL || run->ended)
    return;
  run->stopping = TRUE;
  if (run->pid > 1)
    send_stop (run);
  /* else it has not said who it is yet: it is told as soon as it does */
}

const gchar *
md_run_output (MdRun *run)
{
  return run->output->str;
}

void
md_run_free (MdRun *run)
{
  if (run == NULL)
    return;
  if (!run->ended)
    {
      /* Still running: it frees itself when the tool ends. */
      run->freed = TRUE;
      return;
    }
  g_object_unref (run->process);
  g_string_free (run->pending, TRUE);
  g_string_free (run->output, TRUE);
  g_free (run);
}

gchar *
md_list_disks (GError **error)
{
  gchar       *arguments[] = { "--list", NULL };
  gchar      **argv = md_command (arguments);
  GSubprocess *process;
  gchar       *out = NULL;

  if (argv == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "%s is not installed", TOOL);
      return NULL;
    }
  process = g_subprocess_newv ((const gchar * const *) argv,
                               G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                               G_SUBPROCESS_FLAGS_STDERR_SILENCE, error);
  g_strfreev (argv);
  if (process == NULL)
    return NULL;
  if (!g_subprocess_communicate_utf8 (process, NULL, NULL, &out, NULL, error))
    g_clear_pointer (&out, g_free);
  else if (!g_subprocess_get_successful (process))
    {
      g_clear_pointer (&out, g_free);
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "%s could not read the disks", TOOL);
    }
  g_object_unref (process);
  return out;
}

gchar *
md_disk_sequence (const gchar *disk)
{
  gchar *base = g_path_get_basename (disk);
  gchar *path = g_build_filename (md_sys_root (), "block", base, "diskseq", NULL);
  gchar *text = NULL;

  if (g_file_get_contents (path, &text, NULL, NULL))
    g_strstrip (text);
  g_free (path);
  g_free (base);
  return text;
}
