/* i18n.c - the language of the interface. See i18n.h. */
#include "i18n.h"

static const gchar *language = "en";
static GHashTable  *texts;      /* of the language, or NULL for English */

#ifdef __GLIBC__
/* Counted up, gettext looks again at which language it is to speak. */
extern int _nl_msg_cat_cntr;
#endif

static const MdCatalogue *
catalogue_of (const gchar *name)
{
  const MdCatalogue *c;

  for (c = md_catalogues; c->language != NULL; c++)
    if (g_strcmp0 (c->language, name) == 0)
      return c;
  return NULL;
}

gboolean
md_language_exists (const gchar *name)
{
  return g_strcmp0 (name, "en") == 0 || catalogue_of (name) != NULL;
}

void
md_language_set (const gchar *name)
{
  const MdCatalogue *c = catalogue_of (name);
  GHashTable        *table = NULL;
  const MdText      *t;

  if (c != NULL)
    {
      table = g_hash_table_new (g_str_hash, g_str_equal);
      for (t = c->texts; t->text != NULL; t++)
        g_hash_table_insert (table, (gpointer) t->text,
                             (gpointer) t->translated);
    }
  language = c != NULL ? c->language : "en";
  /* The table before stays: a thread may be reading it, and a change of
   * language is rare. */
  g_atomic_pointer_set (&texts, table);

  g_setenv ("LANGUAGE", language, TRUE);
#ifdef __GLIBC__
  _nl_msg_cat_cntr++;
#endif
}

const gchar *
md_language_get (void)
{
  return language;
}

const gchar *
md_tr (const gchar *text)
{
  GHashTable  *table = g_atomic_pointer_get (&texts);
  const gchar *translated = table != NULL && text != NULL
                                ? g_hash_table_lookup (table, text) : NULL;

  return translated != NULL ? translated : text;
}
