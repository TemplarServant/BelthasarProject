"""The eight name records of a new game, for a port run that starts in a scene (`--scene N`) without one.

Such a run has zeros at $7E:2C23, a state no game with a box on screen has: the port prints nothing for the name and the text
after it moves. `POKE` is the CT_POKEWRAM value that puts there what the new game's op 0x4E writes (Crono ... Epoch, 6 bytes each)."""

NAMES = ('Crono', 'Marle', 'Lucca', 'Robo', 'Frog', 'Ayla', 'Magus', 'Epoch')


def records():
    """The 48 bytes: the CT charset (A = A0, a = BA), 00 to the end of each record."""
    return b''.join(bytes(0xA0 + ord(c) - 65 if c < 'a' else 0xBA + ord(c) - 97 for c in n).ljust(6, b'\0') for n in NAMES)


POKE = ','.join('%04X=%02X' % (0x2C23 + i, b) for i, b in enumerate(records()))
