# How work should spread, when more workers are switched on

Nothing here is built yet. By default the manager runs one server and one indexer, and more wait until one of each works
end to end.

**Indexers steal work.** The manager does not hand out files. Files wait in the database, and an idle indexer takes the
next one by writing a lease on it. An indexer that has nothing left takes files whose lease has run out. So a slow file or
a slow machine holds up only itself, and the manager is not in the path of each file.

**Amdahl's law sets the limit.** With a serial share `s` of the job, `n` workers give a speedup of at most
`1 / (s + (1 - s) / n)`. The serial parts are receiving the upload, resolving names across files, and publishing. Measure
`s` from runs with 1, 2 and 4 indexers. Stop adding indexers when the next one would save little, whatever the queue
length says, and shorten the serial part before raising the limit.

**Queueing theory sets the thresholds.** For servers, waiting time grows without bound as they near full use: with random
arrivals and one queue, it is about `u / (1 - u)` service times at utilization `u`. So the pool grows on utilization well
below 1, not when requests are already late. Little's law (requests present = arrival rate x time in the system) sets the
bound of each shard's queue: the rate a shard sustains times the longest acceptable wait. The present thresholds of
requests per second and the queue of 64 are placeholders until service times are measured.

**Measure with BPF, not load averages.** Run-queue wait and idle time from `sched_switch` show whether more work would run
or only wait. On the build machine the load average was 20 on 16 processors while 29% of samples were idle. Going from 7
to 14 jobs in the other build cut idle samples to 3% and raised compiler processor time by 45%.
