//! Derived net resolution.
//!
//! A `port_map` entry is a connectivity statement, not a naming convention:
//! `B.din => A.dout` and `A.dout => B.din` describe the same wire. This module
//! merges all mutually-referencing pins into nets with union-find, then
//! resolves each net's driver, canonical signal name, and declaration type.
//! Codegen and validation both consume this — reference direction in the
//! `.hdlc` file never matters.

use std::collections::HashMap;

use crate::codegen::resolve_port_type;
use crate::types::*;

/// One resolved net: a maximal set of pins connected through port_map refs.
#[derive(Debug, Clone)]
pub struct Net {
    /// Base (non-slice) refs of every attached pin, sorted by key.
    pub members: Vec<NetRef>,
    /// Members capable of driving the net: instance `Out`/`InOut` ports and
    /// top-level `In`/`InOut` ports.
    pub drivers: Vec<NetRef>,
    /// Resolved signal name (alias > top-port intermediate > driver-derived).
    pub name: String,
    /// Declaration type, resolved against the owning instance's generics.
    /// `None` when no member's port definition could be found in the library.
    pub port_type: Option<PortType>,
    /// True when any member is a top-level port (net routes through a
    /// top-port intermediate; no separate internal signal is declared).
    pub has_top: bool,
}

impl Net {
    /// All distinct aliases attached to any member of this net.
    pub fn aliases<'a>(&self, schematic: &'a Schematic) -> Vec<&'a str> {
        let mut out: Vec<&str> = self
            .members
            .iter()
            .filter_map(|m| schematic.aliases.get(m).map(|s| s.as_str()))
            .collect();
        out.sort_unstable();
        out.dedup();
        out
    }
}

/// All nets of a schematic plus a pin → net index.
pub struct Nets {
    pub nets: Vec<Net>,
    index: HashMap<NetRef, usize>,
    /// The lowest index of the type of each pin (see `lowest_index`).
    lows: HashMap<NetRef, i32>,
}

impl Nets {
    /// Net containing the given pin (slice refs are normalized to base).
    pub fn net_for(&self, r: &NetRef) -> Option<&Net> {
        self.index.get(&r.base()).map(|i| &self.nets[*i])
    }

    /// Signal name for the net containing the given pin.
    pub fn name_for(&self, r: &NetRef) -> Option<&str> {
        self.net_for(r).map(|n| n.name.as_str())
    }

    /// The bits of its net that a reference selects, as offsets from the
    /// lowest bit of the net. `None` is the full net.
    ///
    /// A pin takes its place on the net from its own port_map entry: an
    /// entry with a slice puts the pin on those bits of the target, and the
    /// target can have a place of its own. A reference to the pin connects
    /// to the same bits. A slice uses the index numbers of the pin that it
    /// names: bit 9 of a `(15 downto 8)` port is the second bit of the pin.
    pub fn bits(&self, schematic: &Schematic, reference: &NetRef) -> Option<SliceExpr> {
        let low = |pin: &NetRef| self.lows.get(pin).copied().unwrap_or(0);
        net_bits(schematic, &low, reference)
    }

    /// The lowest index of the type of the pin that a reference names.
    #[cfg(feature = "gui")]
    pub(crate) fn lowest_index_of(&self, r: &NetRef) -> i32 {
        self.lows.get(&r.base()).copied().unwrap_or(0)
    }

    /// Do two drivers of one net conflict? Each driver is on the bits of
    /// the net that `bits` gives, through each pin between it and the net.
    /// The drivers conflict when those bits overlap; disjoint slices of one
    /// vector are fine. A driver on the full net conflicts with each other
    /// driver.
    pub fn drivers_conflict(&self, schematic: &Schematic, a: &NetRef, b: &NetRef) -> bool {
        fn bounds(s: &SliceExpr) -> (i32, i32) {
            match s {
                SliceExpr::Bit(i) => (*i, *i),
                SliceExpr::Range { high, low } => (*low.min(high), *high.max(low)),
            }
        }
        match (self.bits(schematic, a), self.bits(schematic, b)) {
            (Some(x), Some(y)) => {
                let (al, ah) = bounds(&x);
                let (bl, bh) = bounds(&y);
                al <= bh && bl <= ah
            }
            _ => true,
        }
    }
}

/// Union-find with path halving.
struct Uf {
    parent: Vec<usize>,
}

impl Uf {
    fn new(n: usize) -> Self {
        Uf {
            parent: (0..n).collect(),
        }
    }

    fn find(&mut self, mut x: usize) -> usize {
        while self.parent[x] != x {
            self.parent[x] = self.parent[self.parent[x]];
            x = self.parent[x];
        }
        x
    }

    fn union(&mut self, a: usize, b: usize) {
        let (ra, rb) = (self.find(a), self.find(b));
        if ra != rb {
            self.parent[rb] = ra;
        }
    }
}

/// Direction of a pin, looked up from the schematic / library.
pub fn pin_direction(
    schematic: &Schematic,
    lib_map: &HashMap<&str, &ModuleDef>,
    r: &NetRef,
) -> Option<Direction> {
    match r {
        NetRef::TopPort(name) => schematic
            .top_ports
            .iter()
            .find(|p| &p.name == name)
            .map(|p| p.direction.clone()),
        NetRef::InstancePort(inst_name, port_name) => {
            let inst = schematic.instances.iter().find(|i| &i.name == inst_name)?;
            let module = lib_map.get(inst.module_ref.as_str())?;
            module
                .ports
                .iter()
                .find(|p| &p.name == port_name)
                .map(|p| p.direction.clone())
        }
        _ => None, // base() never returns slice variants
    }
}

/// Can this pin drive a net? Instance outputs and top-level inputs push
/// values onto internal signals; InOut can go either way.
fn is_driver_capable(dir: &Direction, is_top: bool) -> bool {
    matches!(
        (is_top, dir),
        (false, Direction::Out | Direction::InOut) | (true, Direction::In | Direction::InOut)
    )
}

/// The type of an instance pin: the bits that the instance connects.
///
/// With a consumer slice the instance connects only those bits of the port
/// (`count(28 downto 24) => net`), so the pin has the width of the slice.
/// Else the pin is the port, with the generics resolved for the instance.
pub fn instance_pin_type(inst: &Instance, module: &ModuleDef, port: &PortDef) -> PortType {
    match inst.consumer_slices.get(&port.name) {
        Some(SliceExpr::Bit(_)) => PortType::StdLogic,
        Some(SliceExpr::Range { high, low }) => PortType::StdLogicVector(Range {
            high: RangeExpr::Literal(i64::from(high.abs_diff(*low))),
            low: RangeExpr::Literal(0),
            dir: RangeDir::Downto,
        }),
        None => resolve_port_type(&port.port_type, &module.generics, &inst.generic_map),
    }
}

/// Declaration type contributed by one member pin, resolved against the
/// owning instance's generic map where possible.
fn member_type(
    schematic: &Schematic,
    lib_map: &HashMap<&str, &ModuleDef>,
    r: &NetRef,
) -> Option<PortType> {
    match r {
        NetRef::TopPort(name) => schematic
            .top_ports
            .iter()
            .find(|p| &p.name == name)
            .map(|p| p.port_type.clone()),
        NetRef::InstancePort(inst_name, port_name) => {
            let inst = schematic.instances.iter().find(|i| &i.name == inst_name)?;
            let module = lib_map.get(inst.module_ref.as_str())?;
            let port = module.ports.iter().find(|p| &p.name == port_name)?;
            Some(instance_pin_type(inst, module, port))
        }
        _ => None,
    }
}

/// The lowest index of a vector type: 8 for `(15 downto 8)`, 0 for
/// `(0 to 7)`. 0 for a type that is not a vector, and for a bound that has
/// no literal value.
pub fn lowest_index(port_type: &PortType) -> i32 {
    let PortType::StdLogicVector(range) = port_type else {
        return 0;
    };
    let literal = |bound: &RangeExpr| match bound {
        RangeExpr::Literal(v) => i32::try_from(*v).ok(),
        RangeExpr::Expr(_) => None,
    };
    match (literal(&range.high), literal(&range.low)) {
        // SystemVerilog `[0:7]` is stored as written, with the 0 in `high`.
        (Some(high), Some(low)) => high.min(low),
        (None, Some(low)) => low,
        _ => 0,
    }
}

/// True when the indexes of a vector type go up from left to right: VHDL
/// `(0 to 7)`, SystemVerilog `[0:7]`.
pub fn is_ascending(port_type: &PortType) -> bool {
    let PortType::StdLogicVector(range) = port_type else {
        return false;
    };
    range.dir == RangeDir::To
        || matches!(
            (&range.high, &range.low),
            (RangeExpr::Literal(high), RangeExpr::Literal(low)) if high < low
        )
}

/// See `Nets::bits`. `low` gives the lowest index of the type of a pin.
fn net_bits(
    schematic: &Schematic,
    low: &dyn Fn(&NetRef) -> i32,
    reference: &NetRef,
) -> Option<SliceExpr> {
    fn slice_of(r: &NetRef) -> Option<&SliceExpr> {
        match r {
            NetRef::TopPortSlice(_, s) | NetRef::InstancePortSlice(_, _, s) => Some(s),
            _ => None,
        }
    }
    fn shift(s: &SliceExpr, by: i32) -> SliceExpr {
        match s {
            SliceExpr::Bit(i) => SliceExpr::Bit(i + by),
            SliceExpr::Range { high, low } => SliceExpr::Range {
                high: high + by,
                low: low + by,
            },
        }
    }
    /// A slice of `pin`, as offsets from the lowest bit of the pin.
    fn offsets(r: &NetRef, low: &dyn Fn(&NetRef) -> i32) -> Option<SliceExpr> {
        slice_of(r).map(|s| shift(s, -low(&r.base())))
    }

    let mut bits = offsets(reference, low);
    let mut pin = reference.base();
    // References can form a loop (`a => b`, `b => a`). Stop at a pin that
    // was already visited.
    let mut visited = std::collections::HashSet::new();
    while visited.insert(pin.clone()) {
        let NetRef::InstancePort(inst_name, port_name) = &pin else {
            break;
        };
        let entry = schematic
            .instances
            .iter()
            .find(|i| &i.name == inst_name)
            .and_then(|i| i.port_map.get(port_name));
        let Some(Some(target)) = entry else { break };
        if matches!(target, NetRef::Constant(_)) {
            break;
        }
        if let Some(place) = offsets(target, low) {
            let lowest = match place {
                SliceExpr::Bit(i) => i,
                SliceExpr::Range { high, low } => high.min(low),
            };
            bits = Some(match bits {
                None => place,
                Some(inner) => shift(&inner, lowest),
            });
        }
        pin = target.base();
    }
    bits
}

pub(crate) fn has_literal_bounds(pt: &PortType) -> bool {
    match pt {
        PortType::StdLogicVector(r) => {
            matches!(r.high, RangeExpr::Literal(_)) && matches!(r.low, RangeExpr::Literal(_))
        }
        _ => true,
    }
}

/// Resolve all nets of the schematic.
pub fn resolve_nets(schematic: &Schematic, library: &[ModuleDef]) -> Nets {
    let lib_map: HashMap<&str, &ModuleDef> = library.iter().map(|m| (m.name.as_str(), m)).collect();

    // Intern every pin seen in a port_map relationship and unite the two
    // sides of each entry.
    let mut ids: HashMap<NetRef, usize> = HashMap::new();
    let mut atoms: Vec<NetRef> = Vec::new();
    let intern = |r: NetRef, atoms: &mut Vec<NetRef>, ids: &mut HashMap<NetRef, usize>| {
        *ids.entry(r.clone()).or_insert_with(|| {
            atoms.push(r);
            atoms.len() - 1
        })
    };

    let mut edges: Vec<(usize, usize)> = Vec::new();
    for inst in &schematic.instances {
        for (port_name, entry) in &inst.port_map {
            let Some(net_ref) = entry else { continue };
            // Constant ties are direct literal associations, not nets.
            if matches!(net_ref, NetRef::Constant(_)) {
                continue;
            }
            let owner = NetRef::InstancePort(inst.name.clone(), port_name.clone());
            let target = net_ref.base();
            let a = intern(owner, &mut atoms, &mut ids);
            // Self-references only mark net identity; the atom alone suffices.
            let b = intern(target, &mut atoms, &mut ids);
            edges.push((a, b));
        }
    }

    let mut uf = Uf::new(atoms.len());
    for (a, b) in edges {
        uf.union(a, b);
    }

    let mut groups: HashMap<usize, Vec<usize>> = HashMap::new();
    for i in 0..atoms.len() {
        let root = uf.find(i);
        groups.entry(root).or_default().push(i);
    }

    // A slice in a reference uses the index numbers of the pin that it
    // names. The lowest index of each pin makes the slice an offset.
    let lows: HashMap<NetRef, i32> = atoms
        .iter()
        .map(|r| {
            let lowest = member_type(schematic, &lib_map, r).map_or(0, |t| lowest_index(&t));
            (r.clone(), lowest)
        })
        .collect();
    let low = |r: &NetRef| lows.get(r).copied().unwrap_or(0);

    let mut nets: Vec<Net> = Vec::new();
    for member_ids in groups.into_values() {
        let mut members: Vec<NetRef> = member_ids.iter().map(|&i| atoms[i].clone()).collect();
        members.sort_by_key(|r| r.to_key());

        let drivers: Vec<NetRef> = members
            .iter()
            .filter(|r| {
                let is_top = matches!(r, NetRef::TopPort(_));
                pin_direction(schematic, &lib_map, r).is_some_and(|d| is_driver_capable(&d, is_top))
            })
            .cloned()
            .collect();

        let has_top = members.iter().any(|r| matches!(r, NetRef::TopPort(_)));

        // Canonical pin for naming: aliased member (drivers preferred) >
        // top-port member > pin on the full net (drivers preferred) > driver
        // > first member. `signal_name` then applies alias / top-intermediate
        // / driver-derived naming for that pin. A pin on a slice of the net
        // has only part of it, so its name on the full net would mislead.
        let canonical = drivers
            .iter()
            .chain(members.iter())
            .find(|r| schematic.aliases.contains_key(r))
            .or_else(|| members.iter().find(|r| matches!(r, NetRef::TopPort(_))))
            .or_else(|| {
                drivers
                    .iter()
                    .chain(members.iter())
                    .find(|r| net_bits(schematic, &low, r).is_none())
            })
            .or_else(|| drivers.first())
            .or_else(|| members.first())
            .cloned()
            .expect("net groups are never empty");
        let name = schematic.signal_name(&canonical);

        // Declaration type: prefer the driver's resolved type, then any
        // member that resolves to literal bounds, then anything available.
        // A pin on a slice of the net has only part of the width, so the
        // pins on the full net come first.
        let type_from = |full_pins_only: bool| {
            let mut candidates = drivers
                .iter()
                .chain(members.iter())
                .filter(|r| !full_pins_only || net_bits(schematic, &low, r).is_none())
                .filter_map(|r| member_type(schematic, &lib_map, r));
            let first = candidates.next();
            match &first {
                Some(pt) if !has_literal_bounds(pt) => {
                    candidates.find(has_literal_bounds).or(first)
                }
                _ => first,
            }
        };
        let port_type = type_from(true).or_else(|| type_from(false));

        nets.push(Net {
            members,
            drivers,
            name,
            port_type,
            has_top,
        });
    }

    // Deterministic order for codegen output and diagnostics.
    nets.sort_by(|a, b| a.name.cmp(&b.name));

    let mut index = HashMap::new();
    for (i, net) in nets.iter().enumerate() {
        for m in &net.members {
            index.insert(m.clone(), i);
        }
    }

    Nets { nets, index, lows }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn module(name: &str, ports: Vec<(&str, Direction)>) -> ModuleDef {
        ModuleDef {
            name: name.into(),
            generics: vec![],
            ports: ports
                .into_iter()
                .map(|(p, d)| PortDef {
                    name: p.into(),
                    direction: d,
                    port_type: PortType::StdLogic,
                    bundle: None,
                })
                .collect(),
            source_path: format!("{name}.vhd").into(),
            source_hash: 0,
            dependencies: Vec::new(),
        }
    }

    fn ab_library() -> Vec<ModuleDef> {
        vec![
            module("mod_a", vec![("dout", Direction::Out)]),
            module("mod_b", vec![("din", Direction::In)]),
        ]
    }

    fn ab_schematic() -> Schematic {
        let mut s = Schematic::new("top", Language::Vhdl);
        s.add_instance("u_a", "mod_a").unwrap();
        s.add_instance("u_b", "mod_b").unwrap();
        s
    }

    #[test]
    fn forward_reference_resolves_single_net() {
        let mut s = ab_schematic();
        s.set_port_map_entry(
            "u_b",
            "din",
            Some(NetRef::InstancePort("u_a".into(), "dout".into())),
        )
        .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1);
        let net = &nets.nets[0];
        assert_eq!(net.members.len(), 2);
        assert_eq!(
            net.drivers,
            vec![NetRef::InstancePort("u_a".into(), "dout".into())]
        );
        assert_eq!(net.name, "u_a_dout");
    }

    #[test]
    fn mutual_references_merge_into_one_net() {
        // The classic footgun: A.dout => B.din AND B.din => A.dout.
        let mut s = ab_schematic();
        s.set_port_map_entry(
            "u_a",
            "dout",
            Some(NetRef::InstancePort("u_b".into(), "din".into())),
        )
        .unwrap();
        s.set_port_map_entry(
            "u_b",
            "din",
            Some(NetRef::InstancePort("u_a".into(), "dout".into())),
        )
        .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1, "mutual refs must not split the net");
        let net = &nets.nets[0];
        assert_eq!(net.drivers.len(), 1);
        assert_eq!(net.name, "u_a_dout", "named from the driver, not the load");
    }

    #[test]
    fn backward_reference_names_from_driver() {
        // Output references the load ("wrong" direction) — still one net,
        // still named from the driving pin.
        let mut s = ab_schematic();
        s.set_port_map_entry(
            "u_a",
            "dout",
            Some(NetRef::InstancePort("u_b".into(), "din".into())),
        )
        .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1);
        assert_eq!(nets.nets[0].name, "u_a_dout");
        assert_eq!(
            nets.name_for(&NetRef::InstancePort("u_b".into(), "din".into())),
            Some("u_a_dout")
        );
    }

    #[test]
    fn slice_refs_unite_base_nets() {
        let mut lib = ab_library();
        lib[0].ports[0].port_type = PortType::StdLogicVector(Range {
            high: RangeExpr::Literal(7),
            low: RangeExpr::Literal(0),
            dir: RangeDir::Downto,
        });
        let mut s = ab_schematic();
        s.set_port_map_entry(
            "u_b",
            "din",
            Some(NetRef::InstancePortSlice(
                "u_a".into(),
                "dout".into(),
                SliceExpr::Bit(3),
            )),
        )
        .unwrap();
        let nets = resolve_nets(&s, &lib);
        assert_eq!(nets.nets.len(), 1);
        assert_eq!(nets.nets[0].name, "u_a_dout");
        assert!(matches!(
            nets.nets[0].port_type,
            Some(PortType::StdLogicVector(_))
        ));
    }

    #[test]
    fn undriven_multi_load_net_has_no_driver() {
        let mut s = Schematic::new("top", Language::Vhdl);
        s.add_instance("u_b1", "mod_b").unwrap();
        s.add_instance("u_b2", "mod_b").unwrap();
        // Multi-load idiom: both inputs share a self-rooted net.
        s.set_port_map_entry(
            "u_b1",
            "din",
            Some(NetRef::InstancePort("u_b1".into(), "din".into())),
        )
        .unwrap();
        s.set_port_map_entry(
            "u_b2",
            "din",
            Some(NetRef::InstancePort("u_b1".into(), "din".into())),
        )
        .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1);
        assert!(nets.nets[0].drivers.is_empty());
        assert_eq!(nets.nets[0].members.len(), 2);
    }

    #[test]
    fn alias_wins_regardless_of_which_member_carries_it() {
        let mut s = ab_schematic();
        s.set_port_map_entry(
            "u_b",
            "din",
            Some(NetRef::InstancePort("u_a".into(), "dout".into())),
        )
        .unwrap();
        // Alias on the LOAD pin, not the driver — merged net still picks it up.
        s.set_alias(NetRef::InstancePort("u_b".into(), "din".into()), "data_bus");
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets[0].name, "data_bus");
    }

    #[test]
    fn top_port_net_uses_intermediate_name() {
        let mut s = Schematic::new("top", Language::Vhdl);
        s.top_ports.push(PortDef {
            name: "led".into(),
            direction: Direction::Out,
            port_type: PortType::StdLogic,
            bundle: None,
        });
        s.add_instance("u_a", "mod_a").unwrap();
        s.set_port_map_entry("u_a", "dout", Some(NetRef::TopPort("led".into())))
            .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1);
        let net = &nets.nets[0];
        assert!(net.has_top);
        assert_eq!(net.name, "led_s");
        // Instance output drives; top Out port is a load.
        assert_eq!(
            net.drivers,
            vec![NetRef::InstancePort("u_a".into(), "dout".into())]
        );
    }

    #[test]
    fn chained_references_merge_transitively() {
        // b1.din => a.dout, b2.din => b1.din — all one net.
        let mut s = ab_schematic();
        s.add_instance("u_b2", "mod_b").unwrap();
        s.set_port_map_entry(
            "u_b",
            "din",
            Some(NetRef::InstancePort("u_a".into(), "dout".into())),
        )
        .unwrap();
        s.set_port_map_entry(
            "u_b2",
            "din",
            Some(NetRef::InstancePort("u_b".into(), "din".into())),
        )
        .unwrap();
        let nets = resolve_nets(&s, &ab_library());
        assert_eq!(nets.nets.len(), 1);
        assert_eq!(nets.nets[0].members.len(), 3);
        assert_eq!(nets.nets[0].name, "u_a_dout");
    }

    // --- net_bits ---

    fn pin(inst: &str, port: &str) -> NetRef {
        NetRef::InstancePort(inst.into(), port.into())
    }

    /// `Nets::bits` for a schematic of `mod_a` and `mod_b` instances.
    fn bits_of(s: &Schematic, reference: &NetRef) -> Option<SliceExpr> {
        resolve_nets(s, &ab_library()).bits(s, reference)
    }

    /// `u_a.dout` is on `bus[low + width - 1 : low]`. `u_b.din` connects to
    /// `u_a.dout` through `reference`, and `u_c.din` references `u_b.din`.
    fn placed(low: i32, width: i32, reference: NetRef) -> Schematic {
        let mut s = ab_schematic();
        s.add_instance("u_c", "mod_b").unwrap();
        let place = SliceExpr::Range {
            high: low + width - 1,
            low,
        };
        s.set_port_map_entry(
            "u_a",
            "dout",
            Some(NetRef::TopPortSlice("bus".into(), place)),
        )
        .unwrap();
        s.set_port_map_entry("u_b", "din", Some(reference)).unwrap();
        s.set_port_map_entry("u_c", "din", Some(pin("u_b", "din")))
            .unwrap();
        s
    }

    proptest::proptest! {
        /// A reference to a pin that is on a slice of the net selects bits
        /// of that slice, and a reference to the reference selects the same
        /// bits.
        #[test]
        fn reference_to_a_placed_pin_stays_in_its_place(
            low in 0i32..64,
            width in 1i32..32,
            x in 0i32..32,
            y in 0i32..32,
        ) {
            let sub_low = x.min(y) % width;
            let sub_high = sub_low + (x.max(y) - x.min(y)) % (width - sub_low);
            let cases = [
                (
                    pin("u_a", "dout"),
                    SliceExpr::Range { high: low + width - 1, low },
                ),
                (
                    NetRef::InstancePortSlice("u_a".into(), "dout".into(), SliceExpr::Bit(sub_low)),
                    SliceExpr::Bit(low + sub_low),
                ),
                (
                    NetRef::InstancePortSlice(
                        "u_a".into(),
                        "dout".into(),
                        SliceExpr::Range { high: sub_high, low: sub_low },
                    ),
                    SliceExpr::Range { high: low + sub_high, low: low + sub_low },
                ),
            ];
            for (reference, expected) in cases {
                let s = placed(low, width, reference.clone());
                proptest::prop_assert_eq!(bits_of(&s, &reference), Some(expected.clone()));
                proptest::prop_assert_eq!(bits_of(&s, &pin("u_b", "din")), Some(expected));
            }
        }
    }

    #[test]
    fn net_bits_of_a_reference_without_a_slice_is_the_full_net() {
        let mut s = ab_schematic();
        s.set_port_map_entry("u_b", "din", Some(pin("u_a", "dout")))
            .unwrap();
        assert_eq!(bits_of(&s, &pin("u_a", "dout")), None);
        assert_eq!(bits_of(&s, &NetRef::TopPort("clk".into())), None);
    }

    #[test]
    fn net_bits_stops_on_a_reference_loop() {
        let mut s = ab_schematic();
        s.set_port_map_entry("u_a", "dout", Some(pin("u_b", "din")))
            .unwrap();
        s.set_port_map_entry("u_b", "din", Some(pin("u_a", "dout")))
            .unwrap();
        assert_eq!(bits_of(&s, &pin("u_a", "dout")), None);
        // A pin that references itself only gives the net its name.
        s.set_port_map_entry("u_a", "dout", Some(pin("u_a", "dout")))
            .unwrap();
        assert_eq!(bits_of(&s, &pin("u_a", "dout")), None);
    }

    // --- drivers_conflict ---

    fn range(high: i32, low: i32) -> SliceExpr {
        SliceExpr::Range { high, low }
    }

    /// `u_c.din` (32 bits) is on `bus[offset + 31 : offset]`. The output
    /// `u_x.dout` drives the slice `x` of `u_c.din`, and the output
    /// `u_y.dout` drives the slice `y` of `bus`.
    fn two_drivers(offset: i32, x: SliceExpr, y: SliceExpr) -> Schematic {
        let mut s = Schematic::new("top", Language::Vhdl);
        s.add_instance("u_x", "mod_a").unwrap();
        s.add_instance("u_y", "mod_a").unwrap();
        s.add_instance("u_c", "mod_b").unwrap();
        s.set_port_map_entry(
            "u_c",
            "din",
            Some(NetRef::TopPortSlice(
                "bus".into(),
                range(offset + 31, offset),
            )),
        )
        .unwrap();
        s.set_port_map_entry(
            "u_x",
            "dout",
            Some(NetRef::InstancePortSlice("u_c".into(), "din".into(), x)),
        )
        .unwrap();
        s.set_port_map_entry("u_y", "dout", Some(NetRef::TopPortSlice("bus".into(), y)))
            .unwrap();
        s
    }

    fn x_and_y_conflict(s: &Schematic) -> bool {
        resolve_nets(s, &ab_library()).drivers_conflict(s, &pin("u_x", "dout"), &pin("u_y", "dout"))
    }

    /// Regression: the two drivers reach `bus` through different pins, and
    /// that alone was a conflict. `u_x` is on `bus[7:0]`, `u_y` on
    /// `bus[15:8]`.
    #[test]
    fn drivers_on_different_bits_through_a_chain_do_not_conflict() {
        let s = two_drivers(0, range(7, 0), range(15, 8));
        assert!(!x_and_y_conflict(&s));
        let s = two_drivers(0, range(7, 0), range(8, 4));
        assert!(x_and_y_conflict(&s));
    }

    proptest::proptest! {
        /// Two drivers conflict when, and only when, their bits on the net
        /// overlap. The place of `u_x` goes through the place of `u_c.din`.
        #[test]
        fn drivers_conflict_when_their_net_bits_overlap(
            offset in 0i32..64,
            x_low in 0i32..32,
            x_len in 1i32..16,
            y_low in 0i32..128,
            y_len in 1i32..16,
        ) {
            let x = range(x_low + x_len - 1, x_low);
            let y = range(y_low + y_len - 1, y_low);
            let s = two_drivers(offset, x, y);
            let x_bits = (offset + x_low)..(offset + x_low + x_len);
            let y_bits = y_low..(y_low + y_len);
            let overlap = x_bits.start < y_bits.end && y_bits.start < x_bits.end;
            proptest::prop_assert_eq!(x_and_y_conflict(&s), overlap);
        }
    }

    #[test]
    fn driver_on_the_full_net_conflicts_with_each_other_driver() {
        let mut s = two_drivers(0, range(7, 0), range(15, 8));
        s.set_port_map_entry("u_y", "dout", Some(NetRef::TopPort("bus".into())))
            .unwrap();
        assert!(x_and_y_conflict(&s));
    }

    proptest::proptest! {
        /// A slice names bits by the index numbers of the pin. The pin
        /// `u_a.dout` has the type `(pin_low + 7 downto pin_low)` and is on
        /// `bus[place_low + 7 : place_low]`, so the index `pin_low + i` of
        /// the pin is the bit `place_low + i` of the net.
        #[test]
        fn slice_index_counts_from_the_lowest_index_of_the_pin(
            pin_low in 0i32..64,
            place_low in 0i32..64,
            i in 0i32..8,
        ) {
            let mut src = module("src", vec![]);
            src.ports.push(PortDef {
                name: "dout".into(),
                direction: Direction::Out,
                port_type: PortType::StdLogicVector(Range {
                    high: RangeExpr::Literal(i64::from(pin_low + 7)),
                    low: RangeExpr::Literal(i64::from(pin_low)),
                    dir: RangeDir::Downto,
                }),
                bundle: None,
            });
            let mut s = Schematic::new("top", Language::Vhdl);
            s.add_instance("u_a", "src").unwrap();
            s.set_port_map_entry(
                "u_a",
                "dout",
                Some(NetRef::TopPortSlice("bus".into(), range(place_low + 7, place_low))),
            )
            .unwrap();
            let reference = NetRef::InstancePortSlice(
                "u_a".into(),
                "dout".into(),
                SliceExpr::Bit(pin_low + i),
            );
            proptest::prop_assert_eq!(
                resolve_nets(&s, &[src]).bits(&s, &reference),
                Some(SliceExpr::Bit(place_low + i))
            );
        }
    }
}
