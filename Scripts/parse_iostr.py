import re, sys

# Prints the maximum number of input or output channels declared in a
# project's PLUG_CHANNEL_IO. Handles multi-line defines (backslash
# continuations) and multi-bus configs such as "0-2.2.2", where the channel
# count is the sum of the buses (matching IPlugProcessor::MaxNChannels).

def read_channel_io(projectpath):
  with open(projectpath + "/config.h") as f:
    text = f.read()

  # Join backslash-continued lines
  text = re.sub(r"\\\s*\n", " ", text)

  match = re.search(r'#define\s+PLUG_CHANNEL_IO\s+"([^"]*)"', text)
  if not match:
    raise ValueError("PLUG_CHANNEL_IO not found in " + projectpath + "/config.h")

  return match.group(1)

def count_channels(busstr):
  return sum(int(n) for n in busstr.split('.') if n.strip() != '')

def main():
  input=sys.argv[1]
  mode=sys.argv[2]

  iostr = read_channel_io(input)

  maxninputs = 0
  maxnoutputs = 0

  for io in iostr.split():
    if '-' not in io:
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
