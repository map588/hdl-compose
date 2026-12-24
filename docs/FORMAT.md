# The `.hdlc` design format

A `.hdlc` file is JSON: a `version` field plus the schematic, flattened into
one object. The authoritative machine-readable schema is
[`hdlc.schema.json`](hdlc.schema.json) (regenerate with `hdlc schema`).
For a working starting point, run:

```sh
hdlc new my_top -l vhdl --example
```

which creates `my_top.hdlc` plus two example HDL sources, wired together.

## Nets and connectivity

Instance ports connect through `port_map` entries. Each entry maps a port of
the instance to a **reference**:

| JSON value                                   | Meaning                       |
|----------------------------------------------|-------------------------------|
| `{"InstancePort": ["u_a", "dout"]}`          | pin `u_a.dout`                |
| `{"TopPort": "clk"}`                         | top-level port `clk`          |
| `{"InstancePortSlice": ["u_a","dout",{"Bit":3}]}` | bit 3 of `u_a.dout`      |
| `{"TopPortSlice": ["data",{"Range":{"high":7,"low":0}}]}` | `data[7:0]`   |
| `{"Constant": "'0'"}`                        | literal tie (emitted verbatim)|
| `null`                                       | explicitly unconnected        |

A slice uses the index numbers of the port that it names: for a port
`std_logic_vector(15 downto 8)`, the bits are 8 to 15. In a `Range`, `high`
is the larger index, also for an ascending port such as `(0 to 7)`.

**A reference is a connectivity statement, not a naming convention.**
`hdlc` merges all mutually-reachable pins into one net, so
`B.din => A.dout` and `A.dout => B.din` describe the same wire — the
direction you write it never matters, and you never need self-references.

Each resolved net gets one signal in the generated HDL, named:

1. the net's **alias**, if one is set (`aliases` map, keyed by any pin of the
   net in string form, e.g. `"u_a.dout": "data_bus"`), else
2. `<top port>_s` when the net touches a top-level port, else
3. `<driver instance>_<driver port>`. When each driver is on a slice of the
   net, the name comes from the pin that has the full net:
   `<instance>_<port>` of the input that the slices drive.

Validation is net-level: a net with **two or more hard drivers** (instance
outputs / top inputs, InOut excluded) is an error; a net with **no driver**
is a warning.

## Places of top-level ports

`top_port_positions` is optional: a map from the name of a top-level port to
its vertical position in the GUI, for each port that the user moved. It has
no effect on the generated HDL.

## Constants

`{"Constant": "<literal>"}` ties an input to a literal, emitted verbatim in
the target language — write `'0'`, `"0101"`, `x"AB"` for VHDL and `1'b0`,
`8'hFF` for SystemVerilog. Constants are direct associations: no signal is
declared. Tying an output to a constant is an error.

Unconnected inputs stay warnings, but note VHDL rejects `open` on an input
without a default value — tie it or connect it.

## Generics

`generic_map` values are free strings, emitted verbatim, with two rules:

- **String generics**: a bare word for a string-typed generic is quoted for
  you (`"OP": "OR"` emits `OP => "OR"`). Already-quoted values pass through.
- **Top-generic passthrough**: a value naming a top-level generic
  (`"DIV": "CLK_DIV"`) is a reference and is never quoted — use this to
  forward top generics into instances.

## Logic gates

An instance whose `module_ref` is one of the names below is a built-in
gate. It needs no source in `library_paths`. The generated HDL has an
assignment for it (`y <= a and b;` in VHDL, `assign y = a & b;` in
SystemVerilog), not an instance of a module.

| `module_ref` | Ports | Type of each port |
|---|---|---|
| `$and`, `$or`, `$xor`, `$nand`, `$nor`, `$xnor` | inputs `a`, `b`; output `y` | one bit |
| `$not` | input `a`; output `y` | one bit |
| `$and_vec`, `$or_vec`, `$xor_vec`, `$nand_vec`, `$nor_vec`, `$xnor_vec` | inputs `a`, `b`; output `y` | vector of `WIDTH` bits |
| `$not_vec` | input `a`; output `y` | vector of `WIDTH` bits |

A vector gate does the operation on each bit. Give its width in
`generic_map`: `{"WIDTH": "4"}`. The default is 8.

Each input of a gate must have a connection or a constant; an input with
none is an error. A port of a gate takes no slice of its own (a reference
to a slice of another net is correct). Give a gate instance a name that is
a legal HDL name, for example `and_0`: the net of its output gets its name
from the instance.

## Groups (hierarchy)

`groups` is a list of named instance sets:

```json
"groups": [
  { "name": "core", "members": ["u_pulse", "u_led"], "parent": null }
]
```

Each group codegens to its own entity/module in its own file: nets crossing
the group boundary become the group's ports (named after the parent top
port where one is involved, else after the net), and the parent level
instantiates the group as `u_<name>`. Top generics referenced inside a
group travel with it automatically. Groups nest via `parent`; children
emit first. With `-o <top file>`, group files are written next to it as
`<group>.<ext>`.

## CLI exit codes

`hdlc validate` exits 0 when clean, 1 with warnings only, 2 with
errors (or when the design fails to load/parse).
