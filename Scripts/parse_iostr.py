import re, sys

# Prints the maximum number of input or output channels declared in a
# project's PLUG_CHANNEL_IO. Handles multi-line defines (backslash
# continuations) and multi-bus configs such as "0-2.2.2", where the channel
# count is the sum of the buses (matching IPlugProcessor::MaxNChannels).
#
# If config.h has several PLUG_CHANNEL_IO defines (e.g. one under
# #ifdef APP_API and another in #else), the maximum across all of them is
# used. The Wasm host allocates buffers from this count, so it must be at
# least as large as whichever configuration the DSP is compiled with.
# Each define is expected to be a single string literal.

def read_channel_ios(projectpath):
  with open(projectpath + "/config.h") as f:
    text = f.read()

  # Join backslash-continued lines
  text = re.sub(r"\\\s*\n", " ", text)

  matches = re.findall(r'#define\s+PLUG_CHANNEL_IO\s+"([^"]*)"', text)
  if not matches:
    raise ValueError("PLUG_CHANNEL_IO not found in " + projectpath + "/config.h")

  return matches

def count_channels(busstr):
  return sum(int(n) for n in busstr.split('.') if n.strip() != '')

def main():
  input=sys.argv[1]
  mode=sys.argv[2]

  iostrs = read_channel_ios(input)

  maxninputs = 0
  maxnoutputs = 0

  for io in " ".join(iostrs).split():
    if '-' not in io:
      sys.stderr.write("parse_iostr.py: ignoring malformed PLUG_CHANNEL_IO token '" + io + "'\n")
      continue
    ninputs, noutputs = io.split('-')
    maxninputs = max(maxninputs, count_channels(ninputs))
    maxnoutputs = max(maxnoutputs, count_channels(noutputs))

  if mode == "inputs":
    print(maxninputs)
  elif mode == "outputs":
    print(maxnoutputs)

if __name__ == '__main__':
  main()
