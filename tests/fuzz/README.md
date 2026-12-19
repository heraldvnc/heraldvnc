# Fuzz targets

libFuzzer targets for parsers that take input from less trusted parties.
They are plain C++ and build on Linux with clang:

    clang++ -g -O1 -fsanitize=fuzzer,address,undefined \
      -I../../common \
      agentprotocol_fuzz.cxx ../../common/herald/AgentProtocol.cxx \
      -o agentprotocol_fuzz
    ./agentprotocol_fuzz -max_total_time=300 corpus/

- `agentprotocol_fuzz`: the agent channel's messages (HV-SEC-4), which
  the server reads from the signed-in user's processes (the pipe on
  Windows, a Unix socket on Linux).

Targets that need the RFB libraries are built in a container with the
libraries instrumented too (nothing is installed on the host):

    docker build -t heraldvnc-fuzz tests/fuzz
    docker run --rm -u $(id -u):$(id -g) -v $PWD:/work/src:ro \
      -v $BUILD:/work/build heraldvnc-fuzz sh /work/src/tests/fuzz/build.sh

`build.sh` also makes `rsakey.pem` for the RSA-AES security types, and
builds `agentprotocol_fuzz` alongside. Run the targets in the same image with
`run.sh`, giving each target its seconds:

    docker run --rm -u $(id -u):$(id -g) -v $PWD:/work/src:ro \
      -v $BUILD:/work/build heraldvnc-fuzz \
      sh /work/src/tests/fuzz/run.sh rfbserver=300 tcpfilter=60

It keeps a corpus per target in `$BUILD/corpus/`, points `FUZZ_RSA_KEY` at
the key, makes UBSan reports fail the run, and goes on to the next target
after a crash; crash inputs land in `$BUILD/crashes/` and the script exits
non-zero at the end.

Inputs that once found a bug are kept in `seeds/<target>/`, named after what
they reproduce (`seeds/cconnection/empty-rect-0x0-fb`); `run.sh` copies them
into the target's corpus before each run, so CI and the nightly run replay
them first. To add one, copy the crash file there under such a name with the
fix that it checks.

- `rfbserver_fuzz`: the server as a remote client sees it, through the real
  `VNCServerST` over a socketpair: version and security handshakes, the
  security types (the first input byte picks a set), ClientInit and the
  client messages. The VNC password is "password".
- `smsgreader_fuzz`: client messages straight into `SMsgReader`, arriving in
  pieces of a size the first input byte sets, so that every message is also
  read split at every point (and too-large clipboards are drained).
- `cconnection_fuzz`: the viewer's side, as a hostile server sees it:
  everything the server sends, through the real `CConnection`,
  `CMsgReader` and `DecodeManager` with every decoder the viewer has, the
  pseudo-encodings and the audio messages. An even first byte has the
  target do the handshake (no security, a 64x48 screen) so the rest is
  server messages; an odd one fuzzes the handshake and ServerInit too.
  The rest of the first byte sets the size of the pieces the stream
  arrives in (1 to 64 bytes, or all at once), through a
  `BufferedInStream` as from a socket, so messages split at every point
  and the restore points get exercised.
  Screens over 2048x2048 are refused. Allow long inputs for the
  compressed encodings: `-max_len=65536`.
- `tcpfilter_fuzz`: `Hosts` entries. Every input must be refused or accepted
  without misbehaving, and an accepted entry, printed and parsed again, must
  come back the same.

The libraries are built with recoverable UBSan, so their reports are only
printed unless `UBSAN_OPTIONS=halt_on_error=1` is set (`run.sh` sets it).

Forgejo CI builds the targets the same way in its Linux image (no extra
image needed). Every push fuzzes `agentprotocol_fuzz` for 2 minutes,
`cconnection_fuzz` for 3, and the server's targets (`rfbserver_fuzz`,
`smsgreader_fuzz`, `tcpfilter_fuzz`) for 3, 3 and 2. A crash fails the job
and its input is kept as an artifact. `.forgejo/workflows/fuzz-nightly.yml`
runs all five for 40 minutes in all every night (the runner stops a job
after an hour), keeping the corpora in the runner's cache from one night to
the next.

`build.sh` builds the libraries on two cores (`JOBS`); pin the container with
`--cpuset-cpus` too.
