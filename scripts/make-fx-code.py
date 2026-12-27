#!/usr/bin/env python3
"""The code running up Data City's towers (assets/images/fx-code.png), made here.

A page of assembly listings for shaders/bg-data-city.frag to read: COLUMNS
listings side by side, each for a processor the arcades and the home computers
of the time ran on, LINES lines long and following on from its own end. The
instructions are drawn at random from each processor's own, with labels to
jump to; they do nothing.

Under them, FOOT more rows of pixels for each of the WORDS the city's code
writes in the air, a pixel for each of its characters, and beside the first the
characters it writes them with, FILL lines of them with no gaps. Two of the
listings print the first words too.

In red the letters as they are; in green and blue the same blurred, for a
tower far enough away that a pixel of the screen takes in several of the
picture's: the shader reads the one that suits the distance.

Run it again after changing something below; it needs Python 3 alone, and
writes the file in place.

    python3 scripts/make-fx-code.py
"""
import os
import random
import struct
import zlib

COLUMNS, WIDTH, LINES = 7, 11, 60   # listings, their characters and lines
CELL_W, CELL_H = 6, 9               # a character's pixels, with its gaps
FOOT, FILL = 36, 4                  # the rows under them, and their lines
WORDS = [["MESS WITH", "THE BEST", "DIE LIKE", "THE REST"],
         ["MY CRIME", "IS THAT", "OF", "CURIOSITY"]]    # from The Mentor's text of 1986
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "assets", "images", "fx-code.png")

# The letters, five by seven, a row a number.
FONT = {
    "A": "0E11111F111111", "B": "1E11111E11111E", "C": "0E11101010110E", "D": "1E11111111111E",
    "E": "1F10101E10101F", "F": "1F10101E101010", "G": "0E11101713110F", "H": "1111111F111111",
    "I": "0E04040404040E", "J": "0702020202120C", "K": "11121418141211", "L": "1010101010101F",
    "M": "111B1515111111", "N": "11191513111111", "O": "0E11111111110E", "P": "1E11111E101010",
    "Q": "0E11111115120D", "R": "1E11111E141211", "S": "0F10100E01011E", "T": "1F040404040404",
    "U": "1111111111110E", "V": "11111111110A04", "W": "1111111515150A", "X": "11110A040A1111",
    "Y": "11110A04040404", "Z": "1F01020408101F",
    "0": "0E11131519110E", "1": "040C040404040E", "2": "0E11010204081F", "3": "1F02040201110E",
    "4": "02060A121F0202", "5": "1F101E0101110E", "6": "0608101E11110E", "7": "1F010204080808",
    "8": "0E11110E11110E", "9": "0E11110F01020C",
    "$": "040F140E051E04", "#": "0A0A1F0A1F0A0A", ",": "00000000060204", ".": "00000000000606",
    ":": "00060600060600", "(": "02040808080402", ")": "08040202020408", "[": "0E08080808080E",
    "]": "0E02020202020E", "+": "0004041F040400", "-": "0000001F000000", "*": "0004150E150400",
    "'": "04040800000000",
    " ": "00000000000000",
}

# Each processor's instructions: ~ a digit of a hexadecimal number, @ one of
# its registers, ! a label.
SETS = [
    # 6502
    (["A", "X", "Y"], ["LDA #$~~", "LDA $~~~~", "LDA $~~,X", "STA $~~~~", "STA $~~~~,X", "LDX #$~~", "LDY #$~~",
                       "INX", "DEX", "INY", "DEY", "TAX", "TYA", "CLC", "SEC", "ADC #$~~", "SBC $~~", "AND #$~~",
                       "EOR #$FF", "ASL A", "LSR A", "ROL $~~", "CMP #$~~", "CPX #$~~", "BNE !", "BEQ !", "BCC !",
                       "JSR !", "JMP !", "BIT $~~~~", "PHA", "PLA", "SEI", "CLI", "RTS", "RTI"]),
    # Z80
    (["A", "B", "C", "D", "E", "H", "L"],
     ["LD @,@", "LD @,(HL)", "LD (HL),@", "LD HL,$~~~~", "LD DE,$~~~~", "LD (DE),A", "LD A,$~~", "LD B,$~~",
      "INC HL", "DEC BC", "INC @", "DEC @", "ADD A,@", "ADD HL,DE", "SUB @", "AND $~~", "OR @", "XOR A", "CP $~~",
      "JR NZ,!", "JR Z,!", "DJNZ !", "CALL !", "JP !", "PUSH AF", "POP HL", "EX DE,HL", "EXX", "LDIR", "OUT ($~~),A",
      "IN A,($~~)", "BIT 7,@", "SET 3,@", "RST $38", "EI", "DI", "RET NZ", "RET"]),
    # 68000
    (["D0", "D1", "D2", "D3", "D6", "D7"],
     ["MOVE @,@", "MOVEQ #~,@", "MOVE (A0),@", "MOVE @,(A1)", "LEA $~~~,A0", "ADD @,@", "ADDQ #1,@",
      "SUBQ #1,@", "SUB.L @,@", "AND #$~~,@", "OR.B @,@", "EOR @,@", "LSL #~,@", "LSR.L #~,@", "SWAP @", "EXT.L @",
      "CLR.L @", "CMPI #~,@", "CMP @,@", "TST.B @", "BTST #~,@", "BNE !", "BEQ !", "BRA !", "BSR !", "DBRA @,!",
      "JSR (A2)", "JMP (A4)", "MULU @,@", "NOP", "RTE", "RTS"]),
    # 8086
    (["AX", "BX", "CX", "DX", "SI", "DI"],
     ["MOV @,@", "MOV @,~~~~H", "MOV [DI],AL", "MOV AL,[SI]", "MOV AH,~~H", "INT 21H", "INT 10H", "INC @", "DEC @",
      "ADD @,@", "SUB @,~~H", "XOR @,@", "AND @,~~~~H", "SHL @,1", "SHR @,1", "ROR AL,1", "CMP @,@", "TEST AL,~~H",
      "JNZ !", "JZ !", "JC !", "LOOP !", "CALL !", "JMP !", "PUSH @", "POP @", "LODSB", "STOSW", "REP MOVSB",
      "OUT DX,AL", "IN AL,60H", "CLI", "STI", "CLD", "RET", "IRET"]),
]


# What prints the words, on a PC and on a 68000.
PRINTS = {
    3: ["PRINT:", "MOV AH,09H", "MOV DX,MSG", "INT 21H", "RET", "", "MSG:", "DB 'MESS '", "DB 'WITH '", "DB 'THE '",
        "DB 'BEST,'", "DB 'DIE '", "DB 'LIKE '", "DB 'THE '", "DB 'REST$'", ""],
    6: ["PRINT:", "LEA MSG,A0", "TRAP #15", "RTS", "", "MSG:", "DC.B 'MESS'", "DC.B 'WITH'", "DC.B 'THE'",
        "DC.B 'BEST'", "DC.B 'DIE'", "DC.B 'LIKE'", "DC.B 'THE'", "DC.B 'REST'", ""],
}


def listing(rng, registers, instructions, first):
    """LINES lines of WIDTH characters at most: `first`, then routines, each after its label."""
    labels = ["%s%02X" % (rng.choice(["L", "SUB", "LP", "IRQ"]), rng.randrange(256)) for _ in range(9)]
    fitting = [i for i in instructions if len(i.replace("@", registers[-1]).replace("!", "SUB00")) <= WIDTH]
    lines, count = list(first), 0
    while len(lines) < LINES:
        if count == 0:
            if lines and len(lines) < LINES - 3:
                lines.append("")
            lines.append(rng.choice(labels) + ":")
            count = rng.randrange(4, 11)
            continue
        text = "".join(rng.choice("0123456789ABCDEF") if c == "~" else rng.choice(registers) if c == "@"
                       else rng.choice(labels) if c == "!" else c for c in rng.choice(fitting))
        lines.append(text)
        count -= 1
    return lines[:LINES]


def write(page, x, y, text):
    """The characters of `text` from a pixel of the page on."""
    for n, letter in enumerate(text):
        for row, bits in enumerate(bytes.fromhex(FONT[letter])):
            for column in range(5):
                if bits & (16 >> column):
                    page[y + 1 + row][x + n * CELL_W + column] = 1.0


def foot(rng, w):
    """The words, a pixel a character, and the characters they are written with."""
    page = [[0.0] * w for _ in range(FOOT * len(WORDS))]
    for part, lines in enumerate(WORDS):
        for at, words in enumerate(lines):
            for n, letter in enumerate(words):
                for row, bits in enumerate(bytes.fromhex(FONT[letter])):
                    for column in range(5):
                        if bits & (16 >> column):
                            page[part * FOOT + 2 + at * 8 + row][(9 - len(words)) * 3 + n * 6 + column] = 1.0
    for line in range(FILL):
        text = ""
        while len(text) < (COLUMNS - 1) * WIDTH:
            text += rng.choice(["MOV", "XOR", "JMP", "INT", "ADD", "SHL", "CMP", "LDA", "STA", "JSR", "BNE", "ROL", "LDX", "DJNZ"])
            text += "".join(rng.choice("0123456789ABCDEF#$") for _ in range(rng.randrange(2, 5)))
        write(page, WIDTH * CELL_W, line * CELL_H, text[:(COLUMNS - 1) * WIDTH])
    return page


def blurred(page, w, h, across, down):
    """The mean of a box round every pixel; the listings join on to themselves, so it goes round."""
    def mean(row, n, size):
        half = size // 2
        total = sum(row[(i - half) % n] for i in range(size))
        out = []
        for i in range(n):
            out.append(total / size)
            total += row[(i + size - half) % n] - row[(i - half) % n]
        return out
    page = [mean(row, w, across) for row in page]
    turned = [mean(list(column), h, down) for column in zip(*page)]
    return [list(row) for row in zip(*turned)]


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))


def main():
    rng = random.Random(1995)
    w, h = COLUMNS * WIDTH * CELL_W, LINES * CELL_H
    page = [[0.0] * w for _ in range(h)]
    for column in range(COLUMNS):
        for at, text in enumerate(listing(rng, *SETS[column % len(SETS)], PRINTS.get(column, []))):
            write(page, column * WIDTH * CELL_W, at * CELL_H, text)
    green, blue = blurred(page, w, h, 3, 3), blurred(page, w, h, 11, 9)
    under = foot(rng, w)
    page, h = page + under, h + len(under)
    green, blue = green + blurred(under, w, len(under), 3, 3), blue + blurred(under, w, len(under), 11, 9)
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            # The blurred ones stronger: thin letters are faint once spread out.
            # In sixteen steps, which take half the room.
            rows += bytes((round(page[y][x] * 255), round(min(1.0, green[y][x] * 1.4) * 15) * 17,
                           round(min(1.0, blue[y][x] * 1.7) * 15) * 17))
    with open(OUT, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(bytes(rows), 9)))
        out.write(chunk(b"IEND", b""))
    print("%s: %d by %d" % (os.path.normpath(OUT), w, h))


if __name__ == "__main__":
    main()
