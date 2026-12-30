# ISA16: SWEET-16 in hardware, simulated in Mariani

ISA16 runs Wozniak's SWEET-16 bytecode while the 65C02 is parked at `SW16`.

## Run it on a Mac

1. Apply the patch in the root of the `macos` branch: `git apply isa16-mariani.patch`
2. Build the Mariani target in Xcode as usual.
3. Start the app from Terminal with the board fitted:
   `APPLEWIN_ISA16=1 /path/to/Mariani.app/Contents/MacOS/Mariani`
   (In Xcode: Product > Scheme > Edit Scheme > Run > Arguments > Environment Variables.)
4. Keep slot 5 empty. It is empty by default.

Without the variable, Mariani behaves as before. With it, a II or II+ gets a
65C02, and the engine stays off until a program sets `EN`.

## Demo

Choose the Apple ][+ in Settings, reset to the `]` prompt, then type:

    CALL -151
    300:A9 89 8D D2 C0 A9 F6 8D D3 C0 A9 69 8D D4 C0 A9
    310:FF 8D D5 C0 A9 01 8D D1 C0 20 89 F6 10 AA 00 11
    320:28 06 12 28 00 51 F2 07 FC 00 60
    300G

A row of 40 asterisks appears. The II+ ROM has no SWEET-16, so the engine drew it.

## Tests

    ./test_isa16 resource/Apple2.rom 100000
    APPLEWIN_ISA16=1 ./machine_test <0 = II, 1 = II+> <engine 0|1> <0 = no IRQ, 1 = timer IRQs, 2 = demo>

`test_isa16` compares the engine with the SWEET-16 interpreter in the original
Apple II ROM, on AppleWin's own 65C02 core.

## Limits

The model works one instruction at a time. It does not simulate RDY, SYNC, BE
or signal timing. Save states do not include the engine.
