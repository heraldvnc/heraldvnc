# Fuzz targets

libFuzzer targets for parsers that take input from less trusted parties.
They are plain C++ and build on Linux with clang:

    clang++ -g -O1 -fsanitize=fuzzer,address,undefined \
      -I../../win -I../../common \
      agentprotocol_fuzz.cxx ../../win/winvnc/AgentProtocol.cxx \
      -o agentprotocol_fuzz
    ./agentprotocol_fuzz -max_total_time=300 corpus/

- `agentprotocol_fuzz`: the agent pipe's messages (HV-SEC-4), which the
  Windows server reads from the signed-in user's processes.
