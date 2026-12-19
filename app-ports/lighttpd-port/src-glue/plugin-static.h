/* Static plugin table for lighttpd on Unikraft (-DLIGHTTPD_STATIC).
 * One PLUGIN_INIT(mod) per statically linked module; order = load order.
 * Must match the mod_*.c files listed in Makefile.uk.
 */
PLUGIN_INIT(mod_access)
PLUGIN_INIT(mod_indexfile)
PLUGIN_INIT(mod_staticfile)
PLUGIN_INIT(mod_dirlisting)
