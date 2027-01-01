# Changelog

Notable changes to ytdlp.cpp, newest first. The section for a version
becomes the GitHub Release notes when its tag is pushed, so add a
`## vX.Y.Z` section here before tagging a release.

## Unreleased

### Added

- RTMP/RTMPE downloads, delegated to ffmpeg (upstream uses
  rtmpdump): the `rtmp`/`rtmpe`/`rtmp_ffmpeg` protocols now
  download instead of failing as unported, with explicit
  errors for resume, `rtmp_conn`, URL userinfo, proxy and
  scheme-mismatched `rtmp_protocol` (see README divergences).
- `websocket_frag` downloader (upstream `WebSocketFragmentFD`):
  ws/wss media fragments are streamed into ffmpeg's stdin over a
  libcurl CONNECT_ONLY tunnel with an in-tree RFC 6455 client
  (distro libcurl is usually built without the WebSocket
  protocol). Bounded handshake/message/total receive
  (max-filesize enforced while streaming), ping/pong and
  fragmented-message handling, explicit errors when libcurl or
  ffmpeg is missing.
- More yt-dlp CLI options are parsed and wired (date ranges
  including relative expressions like `today-2weeks`, batch files,
  `--list-extractors`, get-* fields, playlist reverse/random,
  `--socket-timeout`, `--sleep-interval`/`--max-sleep-interval`,
  `--sleep-requests`, `--console-title`, `--progress-with-newline`
  and breaking match filters). Options that are only recorded in
  params so far are listed under "Known divergences" in the README.
- YouTube Innertube helpers ported from upstream: visitorData /
  dataSyncId extraction (in upstream search order), comment and
  live-chat continuation handling, tab renderers, ytcfg helpers,
  client selection and availability checks.
- SponsorBlock category, segment-retention and API URL helpers
  (segment fetching is not wired yet; see the README).
- Linux ARM64 build in CI and in the release workflow.

### Fixed

- Sleep/timeout option values are validated (non-finite and
  out-of-range values are rejected) and header values containing
  CR/LF are refused.
- Comment entity payloads are indexed by key instead of scanned
  quadratically.
- Windows CI uses the UCRT64 MSYS2 packages after MINGW64 was
  retired upstream.
- A data race on the packed `vector<bool>` fragment results in
  the parallel fragment downloader.

## v0.1.4 - 2026-12-28

### Fixed

- Manifest parsing now shares one construction budget across
  every manifest parsed for an item (previously each top-level
  m3u8/MPD/SMIL/F4M call reset the allowance), charges m3u8
  `NAME` and other retained attribute copies to it, measures
  shared BaseURL/supplemental-codecs strings before copying
  them, caches prepared DASH segment templates for the whole
  parse (including `$RepresentationID$` templates), and caps
  F4M/SMIL sub-manifest nesting depth.
- `--max-filesize SIZE` is now actually wired up in the CLI: it
  was defined in the options table but never parsed, so passing
  it was an unknown-option error. The value (yt-dlp `parse_bytes`
  semantics, e.g. `50k`, `44.6M`) reaches the library
  downloaders as `params["max_filesize"]`, and the CLI download
  paths enforce it (see the transfer-bounds item below for how
  each path is bounded).
- Regex backtracking VM: backreference comparisons (and capture
  copies) are charged to the step budget. Uncharged,
  `^(a+)\1b` over a run of a's compared O(n^2) bytes inside
  O(n) steps (31 ms at 10k a's, 1245 ms at 80k) and the budget
  never fired. Exhausting the budget still reports no match, so
  a legitimate match needing more than the budget is a false
  negative.
- Possessive quantifiers over a single character class (`a++`,
  `[^x]*+`, `.{2,3}+`) run on the backtracking VM as a
  maximal-run instruction instead of reaching `std::regex`,
  which reads `a++` as the nested quantifier `(a+)+` and
  backtracks exponentially. Possessive groups still use the
  `std::regex` fallback.
- The `std::regex` fallback (patterns neither engine accepts)
  now has a 1 s time budget per match, enforced by abandoning
  the worker thread and reporting no match; at most 4 abandoned
  workers may accumulate before fallback matches fail closed
  immediately. Abandoned workers keep burning CPU until they
  finish -- the budget bounds the caller's wait, not total CPU.
  Matches ending exactly at the 256 KiB fallback window edge
  are re-verified with a shifted window and rejected when they
  cannot be verified, instead of false-matching on `$`/`\b` at
  the window end. Matches that start or extend past the window
  can still be missed.
- JS interpreter: whitespace-heavy code is linear again
  (table-driven `separate` scan with whitespace-run skipping,
  interval caches for the function-extraction forward searches,
  and a linear right-hand-side rebuild in the operator
  splitter). 464 KiB of whitespace in nested functions took
  ~18 s before.
- The CLI worker thread no longer retries on a halved stack
  (512 -> 128 -> 32 MiB): if the full 512 MiB stack cannot be
  created, the CLI fails loudly instead of running an execution
  whose stack does not meet the requirement.
  `pthread_attr_setstacksize` return values are checked in the
  CLI runner and in `run_with_regex_stack`.
- `parse_url_authority` fails closed on over-long labels: an
  IDN label whose punycode form exceeds 63 bytes used to throw
  out of the IDNA encoder into cookie/origin/redirect handling;
  ASCII labels over 63 bytes and hosts over 253 bytes are now
  rejected as invalid authorities instead.
- Native HTTP redirects drop sensitive headers on origin
  change using the same allowlist as the external/fragment
  downloaders (everything not known-safe is stripped), not
  just `Authorization`/`Proxy-Authorization`. `X-Api-Key` and
  unknown custom credential headers no longer cross origins.
- CI ccache keys use `~` as the field delimiter (`~` cannot
  appear in a git ref name), so the `restore-keys` prefix for
  one ref can no longer match another ref's cache
  (`main` vs `main-foo`).

- Playlist-disguise detection no longer stops at a 4 KiB
  window: the XML prolog (declaration, comments, processing
  instructions, DOCTYPE, BOM, UTF-16) is scanned in chunks and
  the root element is matched case-insensitively, so a padded
  or lowercase `<mpd>` cannot slip a local DASH manifest past
  the ffmpeg input check. Concat entries are content-checked
  (and must be regular files) instead of trusting the path
  string, and a caller-supplied `-f concat`/`-f dash` input no
  longer exempts itself from the check. Internal `-f` muxer
  choices go through the same allowlist as extractor-supplied
  `ffmpeg_args_out`; FIFO/device inputs and pre-planted
  symlink/hardlink sidecars are refused instead of blocking or
  being read; postprocessor temp files are randomly claimed
  with `O_EXCL` and inode-checked instead of predictable
  `.temp.` names; thumbnail inputs use
  `-f image2 -pattern_type none` so a `%03d` name cannot pull
  in sibling frames.
- ffmpeg `-cookies` scope is version-gated: the `; secure`
  attribute and domain-less host-only form are only emitted
  for ffmpeg >= 9.1, the first release verified to honour
  them. Older or unknown versions get a form that cannot
  widen scope (Secure cookies withheld, host-only cookies
  keep their domain or are withheld for public suffixes).
  Cookie identity is unified between host-only and domain
  forms (no duplicate `Cookie` headers), `load_cookies`
  honours `Max-Age`/`Expires`, and the embedded public
  suffix list is the complete PSL (ICANN + private, 10637
  rules, including wildcard/exception/private-section
  entries), regenerable with
  `scripts/update_public_suffix_list.py`.
- Byte budgets now charge before allocation, not after:
  devalue reviver payloads are parsed under a node/byte
  budget, devalue object construction is linear (40k keys:
  18.4 s -> 0.7 s), manifest templates are rejected before
  expansion when the expanded URL would exceed the cap
  (`$RepresentationID$` amplification), ISM substitution is
  single-pass, and fragment header/metadata writes count
  against `max_filesize` like fragment bodies.
- The `std::regex` fallback reserves its abandoned-worker
  slots before spawning, so parallel hostile patterns cannot
  exceed the cap, and slot exhaustion is an explicit error
  instead of a silent no-match. Possessive/atomic groups run
  on the backtracking VM, the step budget scales with input
  length, `subn` shares one budget across the whole
  substitution, window-edge `\b`/`\B` use the real preceding
  character, and multiple repeats (`a+++b`) are rejected at
  translation like Python.
- `--max-filesize` now bounds transfers while they run on the
  audited paths, not just after completion: plain HTTP
  (including chunked and gzip), HLS segments, fragments and
  merged formats (serialised under a limit so the parts share
  one budget) abort at the limit and discard the partial file.
  Sidecar downloads and ffmpeg conversion outputs are bounded
  where the code controls the transfer or can pass ffmpeg a
  size cap; that is not a guarantee for every byte an external
  tool writes on its own (segment files, temp files, or output
  produced between watchdog polls). External downloaders are
  killed by a polling watchdog once their measured output
  passes the limit -- a fast writer can overshoot between
  polls -- and over-limit output found afterwards is discarded
  whatever the exit code. `Accept-Encoding` is stripped under
  a limit for every tool. The limit is per playlist item, as
  in yt-dlp, not summed over the playlist. Sensitive-header
  classification is one shared exact-match list
  (`Sec-Fetch-Token` and friends are sensitive; the old prefix
  match let them through).
- Note on the v0.1.3 notes below: the byte-budget and
  full-PSL items described there landed after the v0.1.3 tag
  and are part of v0.1.4, not of the v0.1.3 binaries.
- ffmpeg `-cookies` public-suffix judgement now uses the same
  complete embedded PSL as the cookie jar (the ffmpeg side had
  a 71-entry partial list, so host-only cookies for suffixes
  like `com.kp` or `foo.sch.uk` were handed to old ffmpeg with
  a `domain=` that reached every sibling). The scoped-cookie
  version gate parses the patch level and accepts the verified
  8.1.4+ point line as well as >= 9.1 releases; pre-releases
  (`9.1-rc1`, `9.1~rc1`), git builds and a plainly older
  libavformat runtime stay on the safe form. On old ffmpeg,
  Secure cookies for an https input are passed only with plain
  http removed from that input's protocol whitelist, and
  dropped cookies are reported by reason. An m3u8 download
  with no ffmpeg installed falls back to the native HLS
  downloader (non-live) instead of failing.
- IP-literal cookie domains are host-only: `domain=127` /
  `.127.0.0.1` no longer suffix-match `x.127` / `x.127.0.0.1`
  in the jar or in ffmpeg `-cookies`. A `Referer` resent
  cross-origin (redirect, fragment, external tool) is reduced
  to origin form so its path/query token does not leak; the
  initial request keeps the extractor's value. Cookie path
  `""` and `"/"` share one identity, and an unparseable
  `Expires`/`Max-Age` is refused instead of silently becoming
  a session cookie.
- Image-sequence patterns: general media inputs named like
  `frame%03d.jpg` are refused unless `-pattern_type none` is
  in effect (thumbnail conversion keeps working), temp output
  stems have `%` stripped so the claimed temp cannot itself
  become an image2 pattern that spawns sibling files, image
  conversion outputs use `-update 1`, and AVIF thumbnails no
  longer get the image2 demuxer forced on them (GIF already
  did not). Thumbnail type sniffing no longer blocks on a
  FIFO or reads through a symlink.
- `scripts/update_public_suffix_list.py` validates its input
  (section structure, VERSION stamp, rule shape, rule counts)
  and writes nothing on invalid input, instead of embedding
  whatever it was fed.

- Playlist-head detection reads on when a chunk ends in a bare
  `<` (8191 spaces + `<MPD>` used to decide "not XML" at the
  chunk boundary and let the DASH manifest through). Partial
  prolog prefixes at a chunk tail are likewise undecided, not
  allowed.
- Manifest byte budgets are shared per extraction item
  (`ExtractContext`), not reset at every top-level manifest
  parse, and m3u8 `NAME`/`GROUP-ID` attributes are charged
  like other retained attribute values. `BaseURL`,
  supplemental-codec and similar strings are measured and
  charged before they are copied, segment templates are
  prepared once per parse instead of per representation, and
  recursive F4M/SMIL manifests stop at depth 8.
- The shared download budget is reservation-based: unknown-size
  downloads reserve the remaining budget before transferring,
  parallel downloads wait instead of overshooting, stripped
  credit is capped, and failed transfers are charged for what
  they actually received instead of refunding the budget. A
  negative `media_budget` can no longer invert a size check.
- Child processes run in their own process group (Job Object
  on Windows) and the tree is killed on watchdog, timeout,
  output-cap and normal exit, subject to the daemon limits
  below.
  Ctrl-C/SIGTERM/SIGHUP are forwarded to the child's group
  before re-raising. Sidecar ffmpeg no longer runs from the
  caller's cwd, child stdin is `/dev/null` unless explicitly
  inherited (`--exec`, self-restart), captured output has a
  finite default cap, and process runs have a finite default
  timeout. Note: daemons spawned by `--exec` are now killed
  when the command exits.
- The ffmpeg scoped-cookie gate requires the libavformat
  runtime to match the banner generation (a 9.x banner with a
  62.x runtime stays on the safe form), and pre-release
  detection is a distro-suffix allowlist instead of a
  denylist that `~exp1`-style suffixes slipped past. The PSL
  update script rejects exception rules without a wildcard
  parent (e.g. a planted `!co.uk`), duplicate rules and
  malformed labels.
- Regex captures share one copy of the match instead of
  copying per group, `subn` expansion is charged against a
  cap before it is built, repeated searches share one
  budget, and large counted repeats run on the VM instead of
  the `std::regex` fallback. Concat image2 patterns, `%` in
  temp stems/extensions, and truncate-before-validate in
  `sanitize_open` are closed.
- Resuming a partial download no longer double-charges the
  bytes already on disk: a retry that completes within
  `--max-filesize` succeeds instead of aborting and deleting
  the `.part` file (HTTP, fragment and external downloaders).
  Internal retries are charged cumulatively for every byte
  received across attempts, including Range-ignored restarts,
  instead of only the peak attempt.
- HLS `split_indices` fetches each variant playlist once
  (cached by URL), caps and charges the discontinuity index
  count, and sub-manifest fetches (F4M/SMIL and friends) draw
  on a shared hop budget, so branching manifests cannot fan
  out into unbounded fetches. DASH segment-template
  preparation checks the budget before preparing and the
  template cache is an LRU bounded by retained bytes, so a
  ninth distinct template no longer re-prepares on every
  representation.
- The PSL update script pins the known exception rules (any
  new or missing exception is refused, cap 16) and refuses
  mass deletions against the embedded list, so a planted
  exception or a gutted list cannot be embedded. The ffmpeg
  scoped-cookie gate now also requires a libavformat runtime
  floor and treats a missing or unparseable runtime as not
  verified, staying on the safe cookie form. The floor is a
  full (major, minor, micro) tuple -- 62.12.104 for the 8.1.4
  line, 63.16.100 for 9.1 -- because a minor-only floor let
  8.1.0-8.1.3 runtimes (62.12.100-103) through; a runtime
  string without a micro component is not verified.
- Nested counted repeats (`((a{2}){2})...`) compile through
  counter frames or fail with a typed error; expanded pattern
  size is counted with saturation, `std::regex` compile
  errors no longer leak, and Pike-VM and `findall` capture
  copying are charged to the match budget. `subn`/`findall`
  empty-match handling and replacement templates follow
  Python semantics.
- On Linux, child processes are contained in a per-run
  cgroup v2 when the current cgroup is writable, and the
  fallback `/proc` scan also matches session/process group
  with exact token matching. Streaming children honour
  timeouts, and the curl-CLI backend runs through the same
  process runner as other children (stdin is the POST body
  or `/dev/null`, output capped, tree killed) instead of a
  bare fork. SDP detection covers field-line runs without
  `v=0`, sidecar/postprocessor temp names share one
  sanitisation (including `%` and length caps), and image
  pattern checks scan every path component.
- Manifest and validation fetches share one hop + byte pool
  per extraction item: SMIL `is_valid_url` probes, XML
  sub-manifests (F4M/SMIL/ISM/MPD) and HLS master/variant
  playlists charge the hop before fetching and the received
  bytes (including error bodies) against the pool, so
  branching manifests stop at 256 fetches / 64 MiB instead
  of fanning out unbounded. JWPlayer plain/audio/subtitle
  entries count against the format cap like other formats,
  and the m3u8 discontinuity index is counted, not
  materialised per variant. The PSL update script also
  validates the previous list it compares against (planted
  exceptions, gradual deletions and VERSION rollbacks are
  refused).
- `--max-filesize` accounting covers the bytes that used to
  slip past it: a restarted fragment download truncates the
  stale `.part` instead of appending to uncharged bytes,
  external-downloader retries are charged from file
  snapshots even when a tool rewrites the same size with a
  fixed mtime, resume credit is tied to bytes actually on
  disk (no double claim from `keep_fragments` or a
  no-limit retry), and unread HTTP error/overflow bodies
  are charged. A capture cap of 0 is now literal zero
  (first byte exceeds and kills), not unlimited.
- SDP disguise detection scans the whole 1 MiB head instead
  of 32 lines, so field-line padding, junk/comment/blank
  padding before `c=IN IP`, or an `a=rtpmap` line cannot
  hide an RTP SDP from the ffmpeg input check; undecided
  heads at the cap are refused. Long subtitles are not
  refused for containing SDP-shaped lines; a `<`-rooted
  document is (see below).
- Regex single matches on the Pike VM have a step and
  capture-pool budget (fail-closed no-match), the
  `std::regex` fallback size estimate charges empty groups
  and branches and has an absolute cap with slack for
  legitimate long alternations, fallback compilation has a
  deadline, and possessive counted repeats follow Python
  semantics. Image2 pattern checks cover every image2
  extension (including `dpx`/`exr`/`jls`), private temp
  directories and claimed temps keep owner access under
  restrictive umasks, and an ffmpeg `-bsfs` probe without
  a libavformat line falls back to `-version` instead of
  misjudging the build.

- Redirect, retry and disconnect bodies are charged
  cumulatively against the manifest byte pool and the cap
  binds the whole chain (302 hops with large bodies used to
  transfer ~900 KB against a 100-byte charge); raw
  `download_xml` draws on the ambient pool like the parsed
  form. XML trees (manifest, F4M, TTML) are built under a
  64 MiB construction budget with interned element and
  attribute names, so tiny elements or a long namespace URI
  cannot amplify a small document into hundreds of MiB.
  SDP disguise detection raw-scans the full 1 MiB head, so
  a binary prefix, a leading `<`, or a UTF-16 BOM cannot
  hide an SDP body from the ffmpeg input check. External
  downloader snapshot accounting applies to successful
  attempts too (a same-size rewrite ending in exit 0 is
  charged), and tool-internal retries are disabled under
  `--max-filesize` so the charged outer loop owns retries.
  The MSYS2/Cygwin temp/umask handling no longer applies
  to BSD/Solaris. The PSL update script refuses
  future-dated VERSION stamps (which would lock out later
  genuine updates) and budgets rule additions and wildcard
  additions like deletions, so a substitution-plus-padding
  list cannot be embedded. A single unbudgeted regex match
  whose program size times text length is large carries a
  wall-clock deadline (4 s plus a per-byte allowance, 8 s
  total at most) in addition to its step budget.
  Pattern-named `jxl`/`heic`/`heif` thumbnails are refused
  for embedding like other image-sequence patterns, and
  streaming-child teardown runs even when the exit probe
  already reaped the root (MSYS2), so grandchildren are
  not left behind.

- F4M namespace scopes are a persistent chain (own
  declarations only) instead of a copied map per nesting
  level, and TTML charges expanded `{uri}local` attribute
  keys, namespace-declaration copies and per-text-item
  fixed costs, so neither amplifies past the tree budget.
  A redirect chain ending in a refused target still
  reports its intermediate bodies to the byte pool.
  External downloaders do not follow redirects under
  `--max-filesize` (hop bodies overwrite at one plateau,
  invisible to snapshot accounting), and a growth that
  replaced the output file is charged in full. The SDP raw scan applies to
  `<`-rooted text too, `mng` joins the image2 extension
  list, MSYS2/Cygwin children get a sane umask child-side
  at spawn instead of a process-global guard held for a
  whole ffmpeg run, and the PSL script carries cumulative
  anchored churn across updates so gradual substitution
  (delete real rules, pad junk, repeat) is refused.
  `ExtractContext::xml` passes its shared budget and warn
  sink explicitly instead of depending on an ambient one.

- TTML style parents resolve by memoised DFS instead of a
  quadratic fixpoint (10000 reverse-ordered styles took
  ~49 s), and SRT output is capped at 32 MiB so nested
  `<p>` cues cannot amplify a 2 MiB input into 201 MiB.
  External downloaders resolve redirects themselves under
  `--max-filesize` with a charged 1-byte Range probe and
  hand the tool the final URL (ffmpeg gets
  `-max_redirects 0` too); a same-inode truncate+rewrite
  that grows is charged in full via a whole-file hash.
  `run_process` kills the process group immediately when
  its exit probe reaps the root (MSYS2, no WNOWAIT), the
  backtracking step cap drops from 1G to 128M, `mng`
  joins the postprocessor image list, MSYS2 umask guards
  serialise on one mutex, the PSL churn counter only
  re-anchors when it actually exceeds the limit, and the
  remaining direct `download_xml` callers pass their
  shared budget and warn sink explicitly. An F4M root's
  own `xmlns` now applies to itself, and a lone
  `m=...RTP` line is refused as SDP.

- Redirect resolution under `--max-filesize` is
  fail-closed and credential-safe: sensitive headers are
  stripped when the resolved origin differs (Referer is
  reduced to the origin), probe bytes are always charged
  and deducted from the tool's allowance, the probe cap
  is the remaining allowance, only a 200/206 final
  response resolves, and fragments / requested formats /
  ffmpeg inputs are resolved too. TTML style values are
  shared and capped at 1 KiB, XML namespace URI copies
  are charged to the tree
  budget, and direct `download_xml_doc` callers pass
  their shared budget explicitly.

- The redirect probe retains at most 64 KiB in memory,
  carries the cookie jar across hops, deduplicates URLs,
  and is capped at 64 probes / 30 s per download; its
  bytes come out of the reserved allowance, not resume
  credit, and the size watchdog arms after resolution.
  The interned-name map and the F4M namespace-declaration
  map use a randomly seeded hash (a few other maps still
  hash deterministically; see Known limits), namespace
  URIs over 4 KiB are refused, and `xml:id` expands to
  the XML namespace.

### Known limits

- Redirect probing under `--max-filesize` does not carry
  the configured proxy or `--user-agent` (the probe layer has
  no channel for them), so a proxied setup's probe can
  expose the direct IP and a one-time signed URL can be
  consumed by the probe. `YTDLP_CPP_NO_REDIRECT_PROBE=1`
  disables probing entirely (test seam; redirects then
  fail or save the hop body as before).
- Redirect probing retains at most 64 KiB of body, but
  response headers and Set-Cookie are not capped; a
  hostile server can grow the cookie jar in proportion
  to the header bytes it sends within the probe timeout.
- The 30 s probe budget bounds when probes may start; a
  single probe already running can take longer (per-hop
  timeouts), and more than 64 distinct fragment/format
  URLs fail closed under `--max-filesize`.
- Hostile manifests/subtitles can still cost seconds of
  CPU within the tree budget (deep namespace scopes with
  long prefixes, 4 KiB namespace URIs repeated per
  element, and a few remaining deterministic-hash maps);
  memory stays within budget, time does not have a hard
  cap on those paths.

- The XML tree budget and the single-match regex
  deadline are fail-closed: a legitimate document or match
  past either bound is refused / reported as no match
  rather than processed. The SDP raw scan can refuse a
  binary file that happens to contain SDP-shaped lines in
  its first MiB. A genuine PSL update adding more rules
  than the addition budget needs `--allow-large-delta`
  after review, like a mass deletion. External-downloader
  snapshot accounting charges at most one full rewrite per
  attempt; rewrites inside one attempt beyond that are
  bounded by disabling tool-internal retries and internal
  redirects under a size limit, not counted individually.
  A genuine TTML mentioning an SDP-shaped line is refused
  like a disguised SDP. A genuine PSL update whose
  cumulative churn since the anchor exceeds the limit
  needs a reviewed re-anchor (`--allow-large-delta`).

- Some extractor regexes still run on the large worker stack
  or the capped/time-budgeted `std::regex` fallback. When all
  fallback slots are held by abandoned workers, fallback
  matches fail with an explicit error until a slot frees;
  abandoned workers keep burning CPU until they finish.
- A grandchild that calls `setsid` and double-forks is
  captured on native Windows (Job Object) and, on Linux,
  when a writable cgroup v2 delegation is available
  (per-run cgroup, killed as a unit; `YTDLP_CPP_NO_CGROUP`
  opts out). Without cgroup delegation the Linux fallback
  identifies leftovers by ppid descent, by
  session/process-group membership recorded (pid +
  starttime) before the direct child is reaped, and by a
  per-run environment token; a daemon that setsids and
  scrubs its environment before any of those record it --
  roughly, within the first second or between the periodic
  recordings and the child's exit -- can still escape, as
  it can on macOS and the MSYS2 runtime, where only the
  process-group kill applies. A same-uid process that can
  write to the parent cgroup can move itself out of the
  per-run cgroup; unprivileged containment cannot prevent
  that. Cgroup placement failure is warned about once per
  episode and retried with backoff rather than disabling
  containment for the process lifetime.
- StreamingChild deadlines (total timeout, optional idle
  timeout, watchdog) are enforced by a background thread
  even when the caller neither writes nor waits. The idle
  timeout is opt-in (`stream_idle_timeout`, default off)
  and does not apply after stdin is closed; with both
  timeouts disabled a blocked stdin write can still wait
  indefinitely. On Windows a single blocked `WriteFile`
  chunk is bounded by terminating the job object and
  cancelling the write, which is best-effort when no job
  object could be created and a grandchild holds the stdin
  pipe. Windows behaviour is not verified on real Windows.
- Under `--max-filesize`, unknown-size parallel downloads
  serialise on the shared budget (one holds the remaining
  allowance, others wait; no FIFO fairness guarantee), and
  a failed transfer's received bytes stay charged, so a
  later successful resume can count some bytes twice. Both
  are deliberate fail-closed choices. The libavformat
  tuple floors are the lowest known shipped builds for the
  verified lines, not measured from every point release;
  a future 64.x runtime is accepted on generation alone.
- Local-attacker TOCTOU is only partly covered. Swapping an
  intermediate directory during a download is out of scope.
  The final component is protected on the temp-file + rename
  paths (randomly claimed temp files, inode-checked before
  rename), but intermediate directory components are still
  resolved by name, and a few paths (external downloader
  `.part`, Windows `write_text_file`) check the final
  component and then open it as a separate step. None of
  this protects against an attacker who can already write to
  the output directory throughout the download. Windows
  junction/drive-relative behaviour and the external
  downloader watchdog are not verified on real Windows.
- Hardening claims in the v0.1.3 notes below describe the
  audited paths and the budgets/caps in place, not a proof
  that hostile pages, manifests or extractor-supplied
  arguments can never crash, hang or escape the intended
  limits. Windows symlink behaviour is exercised in CI with
  native symlinks; junction handling is not separately
  verified.

## v0.1.3 - 2026-12-26

> This section describes the v0.1.3 tag as shipped. Several
> bullets below note fixes that only landed in Unreleased, and
> the Known-limits bullet is part of the section: excerpting
> the Fixed bullets on their own overstates what the v0.1.3
> binaries do.

YouTube formats that used to be dropped are back, subtitles and
thumbnails work, and Windows can finally run ffmpeg itself. The
rest is hardening: a linear-time regex engine, sanitizer CI, and
another pass over the v0.1.2 leftovers.

### Added

- Subtitles and thumbnails in the CLI: `--write-subs`,
  `--write-auto-subs`, `--all-subs`, `--sub-langs` (regex, `all`,
  `-lang` exclusion), `--sub-format`, `--list-subs`,
  `--convert-subs`, `--embed-subs`, `--write-thumbnail`,
  `--write-all-thumbnails`, `--list-thumbnails`,
  `--convert-thumbnails`, `--embed-thumbnail` and
  `--skip-download`. Embedding/conversion use ffmpeg.
- `--no-cookies` / `--no-cookies-from-browser`. Username/password,
  netrc and OAuth login options are now refused with an explicit
  message pointing at the cookie options instead of "unknown
  option".

- Windows ffmpeg integration: merge (`bestvideo+bestaudio`), `-x`
  audio conversion (including download-while-converting streaming)
  and the ffmpeg postprocessors (subtitle/thumbnail embed, merger,
  extract-audio) now run on Windows through a native
  `CreateProcessW` process runner with correct command-line
  quoting; a bare `ffmpeg` is also found next to the executable
  (`ffmpeg.exe` beside `yt-dlp.exe`) before `PATH`. Windows
  drive/UNC/backslash paths are no longer mangled by the
  local-path safety prefix.

- YouTube signature/`n` solving: tv_samsung cipher formats and
  web_safari HLS formats are merged into the ios/android_vr
  result (30 -> 37 formats on the reference video). The built-in
  JS interpreter solves classic players; current players are
  solved by running a filtered player harness in deno with no
  permissions granted (skipped when deno is unavailable;
  `YTDLP_CPP_NO_YT_SIG=1` disables).

### Changed

- Extractor patterns run on a linear-time (Pike VM) regex engine
  instead of `std::regex` where the pattern fits the supported
  subset, which removes the recursive-backtracker stack
  overflows and catastrophic backtracking on those paths.
  Patterns outside the subset use a step-budgeted backtracking
  VM or a capped `std::regex` fallback (see Known limits).
  Webpage-wide shapes use hand-written linear scans.
- Extractor dispatch is indexed by host, so resolving a URL no
  longer walks every registered extractor.
- Release builds use LTO and are stripped.
- CI runs ASan+UBSan over the full test suite and TSan over the
  threaded tests, including fuzz-style parser tests.
- Internals split up for maintainability (`cli.cpp` and
  `http_fetcher.cpp` are now several focused files; the generic
  extractor got site-named files). No behaviour change intended.

### Fixed

- JS interpreter: a long operator chain (`1+1+...` x 20000)
  segfaulted in `std::regex` instead of hitting the recursion
  limit; it now throws normally.

- Cookie handling no longer trusts malformed URLs: a crafted URL
  could previously make the jar send another site's cookies, or
  store attacker cookies for a victim domain. `Domain=com`-style
  public-suffix cookies, `Secure` cookies set over plain HTTP, and
  malformed `__Host-`/`__Secure-` cookies are rejected, and cookie
  files are created `0600` and never written through a symlink.
- Downloads are restricted to http/https everywhere, including
  redirects, HLS segments and external downloaders (`file://`,
  `ftp://` and friends are refused). ffmpeg inputs get a minimal
  `-protocol_whitelist` per input kind.
- Request headers are validated before sending, and explicit
  cookies and `Authorization`/`Proxy-Authorization` are dropped
  when a redirect crosses origins. Other credential headers
  (e.g. `X-Api-Key`) were still forwarded cross-origin by the
  native fetcher in this release; that is fixed in Unreleased.
- Webpage and manifest fetches have a default size cap (counted
  after decompression). The library downloaders enforce
  `params["max_filesize"]` on the bytes actually received,
  including chunked/gzip responses and fragment downloads, but
  the CLI did not yet expose `--max-filesize` in this release
  (wired up in Unreleased).
- Hostile pages and manifests are bounded on the audited
  paths: regex matching on huge inputs, deeply nested
  JSON/XML/devalue/JS, and manifest fragment expansion
  (`SegmentTimeline` repeats, `$Number%...d$` widths) all have
  caps or budgets. That is not a guarantee that every hostile
  input is crash- and hang-free; see Known limits.
- Output files are written via a random temp name and rename, so
  a pre-planted symlink at the destination (including merge and
  `-x` conversion targets) is replaced instead of followed.
- CI actions are pinned to commit SHAs with least-privilege
  permissions.
- Second hardening pass on the paths above: cookies supplied by
  an extractor (`cookies` / `Cookie` header in the info dict) are
  now validated against the format URL like `Set-Cookie` (a
  crafted `Domain=` can no longer plant cookies for another
  site), two-label public suffixes (`co.uk`, `github.io`, ...)
  are rejected on set and filtered on send, `Domain=` equal to
  the host is host-only, and `Secure` cookies work on loopback.
- External downloaders are restricted from following redirects
  while carrying headers classified as sensitive
  (curl/wget/aria2c/axel/httpie), only the
  cookies for the target URL are handed over (never the whole
  cookie file), ffmpeg no longer receives sensitive headers it
  would resend to every segment, and fragment downloads strip
  sensitive headers cross-origin.
- Extractor-supplied `ffmpeg_args`/`ffmpeg_args_out` are
  filtered through an allowlist intended to keep them from
  adding inputs, extra outputs or widening the protocol
  whitelist; the allowlist reduces that surface but should not
  be read as a proof for every ffmpeg option combination.
  ffmpeg postprocessor outputs go
  through a random temp file + rename like downloads, and concat
  spec / metadata files are never written through a symlink.
- Regex matching is capped by input length,
  catastrophic-backtracking patterns on the backtracking VM hit
  a step budget instead of hanging (the `std::regex` fallback
  had no time budget in this release; added in Unreleased),
  and several
  hand-written scanners that were quadratic on hostile pages
  (HTML comments, og/title, XML entities/namespaces, JS function
  extraction) are linear now. `YTDLP_CPP_NO_BIG_STACK` disables
  the large worker stack and re-enables the crash risk on huge
  pages; the input caps still apply.
- Byte budgets where only counts were capped before: devalue
  expansion, manifest fragment URLs, and the curl-CLI fallback
  now counts decompressed bytes while streaming (gzip bombs stop
  at the cap instead of filling the disk first).
- Header values with control characters are rejected, numeric IP
  spellings (`0x7f.1`, `2130706433`, ...) and IDN hosts are
  normalized/rejected consistently, `data:` HLS keys work again
  (including uppercase scheme), download targets must be regular
  files (FIFO/device/hardlink refused), and Windows reserved
  names include `COM0`/`LPT0`/`CLOCK$` in the library too.
- Known limits: the public-suffix list is a built-in subset, not
  the full PSL; some extractor regexes still run on the large
  worker stack or the capped `std::regex` fallback. An active
  local attacker swapping intermediate directories during a
  download (TOCTOU) is out of scope. The final component is
  protected on the temp-file + rename paths, but the temp name
  created by `make_temp_sibling` is reopened by name (a swap
  window), and the external downloader's `.part` file, the CLI
  sidecar writer and the Windows `write_text_file` path check
  the final component and open it in two steps. Windows
  symlink behaviour is exercised in CI with native symlinks;
  junction handling is not separately verified.

### Known limitations

- No PO token support: formats that require one are still
  dropped.
- Login is cookie-only (`--cookies` / `--cookies-from-browser`);
  username/password, netrc and OAuth are refused explicitly.
- Without deno installed, current YouTube players cannot be
  solved and only the traditional formats are listed (30 instead
  of 37 on the reference video). With deno, signature/`n`
  solving brings back the cipher and HLS formats.
- Merging, audio extraction and subtitle/thumbnail conversion
  need ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.

## v0.1.2 - 2026-12-25

A hardening release. No new features; a round of security and
robustness fixes from external review, verified and fixed in
priority order.

### Fixed

- Path traversal: output paths and archive entries can no longer
  escape the target directory.
- Command injection: arguments passed to external tools (ffmpeg and
  friends) are quoted/validated instead of reaching a shell.
- AES verification: decrypted data is now checked instead of being
  trusted blindly.
- Cookie files are written with restrictive permissions.
- Streaming downloads enforce a memory cap instead of buffering
  without limit.
- Data races found under ThreadSanitizer are fixed; TSan runs clean.
- Various crash and Windows portability fixes.

### Changed

- Releases now ship `SHA256SUMS` next to the Linux tarball and
  Windows zip, so downloads can be verified.
- Full test suite green on Linux and Windows: ctest 143/143.

### Known limitations

- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies with `--cookies` or
  `--cookies-from-browser`.
- No subtitle or thumbnail post-processing.
- Merging and audio extraction need ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.

## v0.1.1 - 2026-12-25

Speed and Windows. Downloads got much faster, and the Windows zip
now runs standalone outside MSYS2.

### Added

- Windows x86_64 zip with the runtime DLLs and a CA bundle next to
  the exe, so HTTPS works without MSYS2 installed.
- `-x` audio extraction (mp3, wav, opus, ... via ffmpeg).
- Update check: at most once a day, the CLI warns on stderr when a
  newer release exists. Disable with `--no-update-check` or
  `YTDLP_CPP_NO_UPDATE_CHECK=1`.

### Changed

- Downloads use parallel Range requests with hedging: a chunk still
  running after ~0.7s is re-requested on a fresh connection and the
  first finisher wins (`YTDLP_CPP_HEDGE_MS=0` disables it).
- Best-audio selection prefers format 251 (opus, 48 kHz), matching
  upstream, instead of 140.

### Performance

Measured on real hardware against yt-dlp on the same machine, same
YouTube video, extraction included, median of interleaved runs:

- `-F` format listing: 18-19x faster
- m4a download: 12-13x faster
- mp4 (merged): 4.9x faster
- mp3 (`-x`): 4.0-4.9x faster
- wav (`-x`): 9.7-11x faster

Absolute numbers move with the network; see the README for the raw
times.

### Known limitations

- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies with `--cookies` or
  `--cookies-from-browser`.
- No subtitle or thumbnail post-processing.
- Merging and audio extraction need ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.

## v0.1.0 - 2026-12-25

First public release: a C++17 port of yt-dlp as a standalone CLI.

### Added

- 1,769 extractors registered, nearly every upstream class.
- YouTube support through Innertube: format listing and downloads.
- CLI compatible with the common yt-dlp flags (`-F`, `-f`, `-j`,
  `-g`, `-s`, `-o`, ...).
- Cookie support: `--cookies` and `--cookies-from-browser`.
- Linux x86_64 binary tarball. OpenSSL is the only build
  dependency; libcurl is dlopened at runtime.

### Known limitations

- Linux binary only; no Windows build yet.
- No `-x` audio extraction yet.
- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies.
- No subtitle or thumbnail post-processing.
- Merging needs ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.
