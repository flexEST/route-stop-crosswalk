# Route Stop Crosswalk

Preflight a transit stop-ID migration against the **outgoing timetable** before a feed cutover. An explicit replacement may refer to a valid ID but still put riders on the opposite-direction platform, move them under the wrong station, or merge two previously distinct stops. This CLI checks the structural evidence and emits a reviewable old-to-new timetable call plan only when every check passes.

## Try it

Requires a C++17 compiler. No dependencies or network access at runtime.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -pedantic route_stop_crosswalk.cpp -o route-stop-crosswalk
./route-stop-crosswalk examples/old.tsv examples/new.tsv examples/mapping.tsv examples/trips.tsv
```

The synthetic Green line uses a renamed interchange and two replacement platforms. Its outbound call at sequence 10 moves from `C-north` to `Hub-A`; its Museum stop is unchanged. Changing the corresponding mapping to `Hub-B` blocks the plan and prints why to stderr. The retired depot is allowed because no trip calls at it.

## Prepare four tab-separated files

| Input | Exact header fields | Meaning |
|---|---|---|
| Old and new stop indexes | `stop_id`, `parent_id`, `direction` | Empty parent denotes a top-level stop; a platform has a direction-neutral top-level parent |
| Crosswalk | `old_id`, `new_id` | Explicitly replace an old ID, or use `-` to retire it |
| Outgoing timetable calls | `trip_id`, `sequence`, `stop_id`, `direction` | Sequence is a positive integer unique within each trip |

Use literal tabs, no quoted fields, and UTF-8 IDs. IDs are case-sensitive and never matched by name or proximity. If a stop has no explicit decision, the same ID in the incoming index is its candidate. Direction is `0`, `1`, or `*` for neutral/unspecified. A change from specific to neutral is allowed; moving to a different or newly restricted direction is blocked. A trip's declared direction, if any, also checks its unspecified calls. Map the parent station as well when you rename it.

- **0:** whole plan on stdout, ordered by trip ID and numeric sequence.
- **1:** unsafe mapping or orphaned timetable calls, findings on stderr, no plan.
- **2:** malformed input or usage error, no plan.

Many-to-one replacements are intentionally blocked, even if the target is an otherwise unchanged ID. Treat planned platform consolidation as a separately reviewed timetable change. Missing replacements are blocking only when the outgoing timetable still references the old stop or a mapped platform needs the missing parent.

This validates a normalized export, not a raw GTFS archive. It does not prove that coordinates, walking access, or in-service schedules match; review those separately before publishing. The tool doesn't modify feed files.

## Tests

```sh
python3 test_cli.py ./route-stop-crosswalk
```

MIT licensed.
