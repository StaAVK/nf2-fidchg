# How it works

This page describes why the standard FID transition fails on nForce2 and the sequence `fidchg` uses instead. It
applies to every supported CPU. Desktop processors also have to be unlocked first, which has nothing to do with
nForce2: see [PowerNow! on desktop processors](desktop-cpus.md).

The northbridge is not publicly documented. Its behaviour described here was observed on ASUS A7N8X-X
rev 2.00 with a hardware debugger attached to the CPU.

## Registers

| Register | Name | Use |
|---|---|---|
| MSR `C001_0041` | FIDVID_CTL | Starts a transition: new FID, FIDC bit, SGTC. |
| MSR `C001_0042` | FIDVID_STATUS | Current, boot and maximum FID. |
| MSR `C001_0103` | SpecCycBase | Address of the CPU's special cycles, bits 31:0. |
| MSR `C001_0104` | UpperAddr | Bit 0: address bit 32 of the CPU's special cycles and I/O cycles. |
| `0:0.0` reg `E0` | — | Bits 30:26: FID latched by the northbridge. |
| `0:0.0` reg `E4` | — | Bit 28: FID_Change enable. |
| I/O ports `84h`–`87h` | In the DMA page register range | `84h`: carries the FID to the northbridge. `87h`: I/O lag check. |

## Standard FID transition

Software writes MSR `C001_0041` (FIDVID_CTL) with the new FID, FIDC = 1 and a non-zero SGTC. The CPU then:

1. sends the FID_Change special cycle to the northbridge; the FID is in the second dword of the cycle;
2. waits until the northbridge disconnects it from the bus;
3. switches its PLL to the new multiplier and waits SGTC bus clocks;
4. waits until the northbridge connects it again.

Before reconnecting the CPU, the northbridge loads the CPU bus timings for the new FID from a table in the
BIOS ROMSIP, one row per FID.

The northbridge responds to FID_Change only when bit 28 of `0:0.0` register `E4` is set. With the bit clear,
the CPU waits for a disconnect that never comes and hangs. `fidchg` sets the bit before every transition.

## Problem on nForce2

The transition itself completes: the CPU runs at the new multiplier. After it, every write to a device
behind the south bridge (I/O ports, PCI configuration space, MMIO) arrives with the data of the write made
three writes earlier (I/O lag 3). Windows crashes within seconds. Only a board reset clears the lag.

Cause: the northbridge and the south bridge (MCP2) are connected by a HyperTransport link. The rest of this
paragraph is a model derived from measurements, not documented behaviour. The northbridge sends each write to
the south bridge as a command and data, which wait in separate queues. Data is queued in dwords, four bytes
each. The command states how many dwords belong to it, and the south bridge takes that many from the data
queue. FID_Change is the only special cycle that is eight bytes long. For it the northbridge puts a 16-byte
block, four dwords, into the data queue, while its command declares one dword. The south bridge takes one
dword; the other three stay in the queue ahead of the data of every later write.

![Command and data queues during the standard FID transition](images/queue-standard.svg)

The figures on this page follow this model. For clarity they show several writes waiting at once.

## fidchg sequence

Approach:

- the CPU's own 8-byte FID_Change is sent to an address the northbridge does not decode, so it never reaches
  the queue;
- the driver sends FID_Change to the northbridge itself, as a 4-byte write, which does not shift the queue;
- the 4-byte cycle has no room for the FID, so the FID is passed to the northbridge through the queue
  beforehand.

Steps 2–6 run with interrupts disabled, without pauses:

| Step | Action | Purpose |
|---|---|---|
| 1 | Set bit 28 of `0:0.0` register `E4` | Enable FID_Change handling in the northbridge. |
| 2 | Write the FID (`03` for 13x and up) four times as a dword to I/O port `84h` | Place the FID in the northbridge queue. |
| 3 | Uncached dword write of `0007_0002` to the special cycle address (`1_F800_0000` after reset) | FID_Change for the northbridge: it starts the transition and takes the FID from step 2. |
| 4 | Clear bit 0 of MSR `C001_0104` (UpperAddr) | Move the CPU's special cycles below 4 GB, where the northbridge does not decode them. The CPU's own FID_Change in step 5 is dropped there. |
| 5 | Write MSR `C001_0041` (FIDVID_CTL): FID, FIDC = 1, SGTC | The CPU switches its multiplier. The northbridge, started in step 3, disconnects and reconnects it. |
| 6 | Restore MSR `C001_0104` (UpperAddr) | Special cycles and I/O cycles go to the northbridge again. |

The same queues during this sequence:

![Command and data queues during the fidchg sequence](images/queue-fidchg.svg)

### Step 2: FID for the northbridge

- The northbridge takes the FID for the 4-byte FID_Change from its queue: the data of the fourth-last write
  to the south bridge before step 3. This position was found by experiment. The driver therefore writes the
  FID four times in a row.
- The northbridge receives CPU writes in a buffer of eight-byte slots; address bits 2:0 select the byte within
  a slot. The FID is read from the upper four bytes of a slot. A dword written to `84h` lands there, one
  written to `80h` does not.
- Port `84h` lies in the DMA page register range but has no function; on the tested board ports `84h`–`86h`
  do not even keep a written value. A dword write to `84h` also writes ports `85h`–`87h`. Port `87h` is a
  real register, the page register of DMA channel 0. The channel is normally free, but the driver still saves
  the port and restores it afterwards.
- `84h` is not the only port that works: one more I/O port of the south bridge was tested. Both have address
  bit 2 = 1 (upper four bytes of a slot). Other such addresses were not tested. `84h` is used because writing it
  is harmless.
- The ROMSIP table has 16 rows, for FID `00`–`0F` (5x to 12.5x). Multipliers from 13x up have FID codes `10` and
  above, outside the table. If such a code is sent to the northbridge, the CPU hangs or loses access to memory
  until a board reset. For these multipliers the driver sends FID `03` (12.5x) to the northbridge and the real
  FID to the CPU. Both were tested for every multiplier from 13x to 24x. The tests were short and do not show
  that the CPU is stable at these speeds.

### Step 3: FID_Change from the driver

- The CPU sends the Halt and Connect special cycles as writes to the address in MSR `C001_0103` (SpecCycBase),
  with address bit 32 taken from bit 0 of MSR `C001_0104` (UpperAddr). After reset this gives `1_F800_0000`. The
  driver reads both MSRs and computes the address.
- The northbridge decodes an uncached write to this address as a special cycle. `0007_0002` is the
  FID_Change code.
- The write is four bytes long and does not shift the queue.
- The address is above 4 GB. With `/PAE` the driver maps it directly. Without `/PAE` it builds a temporary
  uncached 4 MB page; the PSE-36 feature of the CPU allows such a page to point above 4 GB. The page exists
  only while interrupts are disabled.

### Steps 4–6: dropping the CPU's own FID_Change

- Bit 0 of MSR `C001_0104` (UpperAddr) is address bit 32 of every special cycle and I/O cycle the CPU sends. This
  includes the CPU's own FID_Change, although its address does not depend on SpecCycBase. Clearing the bit moves
  these cycles below 4 GB. The northbridge does not decode them there: the cycle is dropped and the queue is not
  affected.
- In step 5 the CPU still waits for the disconnect. The northbridge, started in step 3, disconnects the CPU,
  loads the ROMSIP row for the FID from step 2 and reconnects it. Meanwhile the CPU switches its PLL.
- While bit 0 is clear, the CPU's I/O cycles are dropped too. This is why steps 2–6 run with interrupts
  disabled and without pauses.

### Verification

After the transition the driver reads two results and the utility checks them:

- MSR `C001_0042` (FIDVID_STATUS): the current FID must equal the requested one;
- I/O lag must be 0. The driver writes 16 different values to port `87h` and reads each one back. Without
  lag each read returns the value just written; with lag N it returns the value written N writes earlier.
  Any register behind the south bridge that reads back what was written would do. `87h` is the page register
  of DMA channel 0, which is normally free; the driver restores its value after the check.

`fidchg set` prints both and warns if either is wrong.

## Settle time (SGTC)

SGTC is the number of bus clocks the CPU waits for its PLL after the switch. The defaults match the Award BIOS
of the tested board, about 100 µs. The values are hexadecimal:

| Bus clock | SGTC |
|---|---|
| 100 MHz | `2710` |
| 133 MHz | `3415` |
| 166 MHz | `411A` |
| 200 MHz | `4E20` |

`--sgtc` sets another value.

## Limits

- Interrupts are disabled for about 150 µs per transition. SMI cannot be masked this way; an I/O access by
  an SMI handler inside this window would be lost. Not observed on the tested board.
- Other bus masters (disk DMA, USB, network) keep running during the transition. Behaviour under heavy load
  is still being tested.
- Only one board was tested. ROMSIP tables on other boards may differ, and some multipliers may hang.
