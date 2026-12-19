/*
 * release.h — manually written for the Unikraft port.
 *
 * Upstream generates this from mkreleasehdr.sh based on git state. We ship
 * a static stand-in so the build does not depend on having git in the
 * sandbox PATH. Update REDIS_BUILD_ID when re-cutting the port.
 */
#ifndef __REDIS_RELEASE_H
#define __REDIS_RELEASE_H

#define REDIS_GIT_SHA1 "uk-stageB"
#define REDIS_GIT_DIRTY "0"
#define REDIS_BUILD_ID "unikraft-stageB-20260511"
#include "version.h"
#define REDIS_BUILD_ID_RAW REDIS_VERSION REDIS_BUILD_ID REDIS_GIT_DIRTY REDIS_GIT_SHA1

#endif
