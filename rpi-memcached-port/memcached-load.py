# memcached-load.py — get of one key on C connections (C processes) for SECONDS, one request at a time per connection
#
#   python3 memcached-load.py <IP> <C> <SECONDS>      prints "c<C> req_per_s=<n>"
#
# The same loop as memcached-client.sh (python3 only), without the checks, so kvm-local-pi.sh can run it on the Pi itself.
import multiprocessing as mp, socket, sys, time

ip, c, sec = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
mp.set_start_method("fork")


def conn():
    s = socket.create_connection((ip, 11211), timeout=5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s, s.makefile("rb")


s, f = conn()
s.sendall(b"set bench 0 0 5\r\nhello\r\n")
f.readline()


def worker(q):
    s, f = conn()
    n, end = 0, time.time() + sec
    while time.time() < end:
        s.sendall(b"get bench\r\n")
        for _ in range(3):
            f.readline()
        n += 1
    q.put(n)


q = mp.Queue()
ps = [mp.Process(target=worker, args=(q,)) for _ in range(c)]
[p.start() for p in ps]
[p.join() for p in ps]
print("c%d req_per_s=%.0f" % (c, sum(q.get() for _ in ps) / sec))
