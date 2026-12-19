# Redis: license notice

Redis 7.4.5 is **not** under a BSD license. Since version 7.4 Redis is available under a choice of two
licenses, the Redis Source Available License v2 (RSALv2) or the Server Side Public License v1 (SSPLv1).
Their full text is in `LICENSE.txt` of the release tarball (<https://download.redis.io/releases/redis-7.4.5.tar.gz>).
Portions remain available under the BSD 3-Clause license (`REDISCONTRIBUTIONS.txt` in the tarball). The bundled libraries (hiredis, Lua, jemalloc and others) have their own licenses.

This repository contains no Redis source file. It has:

- `patches/0001-setcpuaffinity-no-op.patch`: a change to one file of Redis;
- `src/release.h`: written for this port in place of the header that Redis generates at build time;
- `Makefile.uk`: the list of source files and compiler flags.

`../fetch-sources.sh redis` downloads Redis from its own site. Whoever downloads it has to follow
the license of Redis.

## Images built with Redis

A built image contains Redis itself. This repository has no such image, and none should be attached to a
release of it. Before passing an image on, read the license of Redis: RSALv2 does not allow distributing
the software in a way that makes its functionality available to third parties, and SSPLv1 requires the
source to be offered under its terms.

## Notice of `src/setcpuaffinity.c`

The patch quotes lines of this file, which has its own permission notice:

```
Copyright (C) 2020  zhenwei pi

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN
NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
USE OR OTHER DEALINGS IN THE SOFTWARE.
```

## Not verified

Whether this form (a patch, a notice and a download script) satisfies the license of
Redis has not been checked by a lawyer.
