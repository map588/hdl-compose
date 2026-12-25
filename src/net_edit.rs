//! Edits of a net as a whole: join two nets, and take one pin off a net.
//!
//! A pin has one `port_map` entry, thus one reference to another pin. An
//! entry holds the pin itself on its net, and also each pin that refers to
//! it. A write over an entry can thus split a net. The two functions here
//! change the entries such that no other pin loses its connection.

use std::collections::{HashMap, HashSet};

use crate::nets::{Net, Nets, pin_direction, resolve_nets};
use crate::types::*;

/// Join the net of `load` and the net of `driver` into one net. A pin with
/// no connection counts as a net of one pin. `driver` can have a slice; then
/// the net of `load` goes on those bits.
///
/// `Ok(false)` when the two pins are on one net already. On an error the
/// design does not change.
pub fn join_nets(
    schematic: &mut Schematic,
    library: &[ModuleDef],
    load: &NetRef,
    driver: &NetRef,
) -> Result<bool, String> {
    let lib_map = lib_map(library);
    let nets = resolve_nets(schematic, library);
    let (load_net, driver_net) = (nets.net_for(load), nets.net_for(driver));
    if let (Some(a), Some(b)) = (load_net, driver_net)
        && a.members == b.members
    {
        return if nets.bits(schematic, load) == nets.bits(schematic, driver) {
            Ok(false)
        } else {
            Err("the pins are on different bits of one net; disconnect one first".into())
        };
    }

    // Two pins that drive cannot share a net. Name them: the user removes
    // one of them from its net first.
    let load_drivers = hard_drivers(schematic, &lib_map, load_net, load);
    let driver_drivers = hard_drivers(schematic, &lib_map, driver_net, driver);

    // A top-level port has no entry, so one entry of an instance pin must
    // lead to it. The entries of a net are enough for one such port.
    let top = |net: Option<&Net>, pin: &NetRef| {
        let members = net.map_or_else(|| vec![pin.base()], |n| n.members.clone());
        members.into_iter().find_map(|m| match m {
            NetRef::TopPort(name) => Some(name),
            _ => None,
        })
    };
    let two_tops = top(load_net, load).zip(top(driver_net, driver));

    let mut joined = None;
    if two_tops.is_none() {
        let candidates = [(load, driver), (driver, load)];
        for (from, to) in candidates {
            // The entry of the free pin takes its full net along, so `from`
            // must be on all bits of that net.
            if nets.bits(schematic, from).is_some() {
                continue;
            }
            let Some(root) = free_pin(schematic, &lib_map, &from.base()) else {
                continue;
            };
            let mut next = schematic.clone();
            let target = target_ref(schematic, &lib_map, to);
            let from_net = if from == load { load_net } else { driver_net };
            for pin in pins_to_point(schematic, &nets, from_net, &root) {
                set_entry(&mut next, &pin, Some(target.clone()));
            }
            // An input pin that is the root of a net refers to itself.
            if target == to.base()
                && entry(&next, &target).is_none()
                && !is_driver(schematic, &lib_map, &target)
            {
                set_entry(&mut next, &target, Some(target.clone()));
            }
            joined = Some(next);
            break;
        }
    }

    if !load_drivers.is_empty() && !driver_drivers.is_empty() {
        // Drivers on different bits of one vector are correct.
        let conflict = joined.as_ref().is_none_or(|next| {
            let nets = resolve_nets(next, library);
            load_drivers.iter().any(|a| {
                driver_drivers
                    .iter()
                    .any(|b| nets.drivers_conflict(next, a, b))
            })
        });
        if conflict {
            return Err(format!(
                "only one driver per net: {} and {}; disconnect one first",
                load_drivers[0].to_key(),
                driver_drivers[0].to_key()
            ));
        }
    }
    if let Some((a, b)) = two_tops {
        return Err(format!(
            "a net can have one top-level port: '{a}' and '{b}'; disconnect one first"
        ));
    }
    let Some(mut next) = joined else {
        return Err("these two nets cannot be joined; disconnect one pin first".into());
    };

    // One net has one alias. The alias of the net of the driver stays.
    let aliased = |net: Option<&Net>, pin: &NetRef| -> Vec<NetRef> {
        net.map_or_else(|| vec![pin.base()], |n| n.members.clone())
            .into_iter()
            .filter(|m| schematic.aliases.contains_key(m))
            .collect()
    };
    if !aliased(driver_net, driver).is_empty() {
        for pin in aliased(load_net, load) {
            next.remove_alias(&pin);
        }
    }
    *schematic = next;
    Ok(true)
}

/// Take one pin off its net. The other pins of the net stay connected to
/// each other. False when the pin has no connection.
pub fn detach_pin(schematic: &mut Schematic, library: &[ModuleDef], pin: &NetRef) -> bool {
    let pin = pin.base();
    let lib_map = lib_map(library);
    let nets = resolve_nets(schematic, library);
    let own = entry(schematic, &pin).cloned();

    // The pins that refer to this pin, in a fixed order.
    let mut followers: Vec<(NetRef, NetRef)> = Vec::new();
    for inst in &schematic.instances {
        for (port, target) in &inst.port_map {
            let follower = NetRef::InstancePort(inst.name.clone(), port.clone());
            if let Some(target) = target
                && target.base() == pin
                && follower != pin
            {
                followers.push((follower, target.clone()));
            }
        }
    }
    followers.sort_by_key(|(follower, _)| follower.to_key());
    if own.is_none() && followers.is_empty() {
        return false;
    }
    let rest: Vec<NetRef> = nets.net_for(&pin).map_or_else(Vec::new, |net| {
        net.members.iter().filter(|m| **m != pin).cloned().collect()
    });

    let target = own.filter(|t| {
        !matches!(t, NetRef::Constant(_)) && t.base() != pin && !is_gone(schematic, &lib_map, t)
    });
    if let Some(target) = target {
        // The followers go to the pin that this pin refers to.
        for (follower, reference) in &followers {
            let next = through(&nets, reference, &target);
            set_entry(schematic, follower, Some(next));
        }
    } else {
        // This pin is the root. One follower on all bits takes its place. A
        // pin that drives comes first, as the other pins then refer to it.
        while !followers.is_empty() {
            let lead = followers
                .iter()
                .position(|(f, r)| *r == pin && is_driver(schematic, &lib_map, f))
                .or_else(|| followers.iter().position(|(_, r)| *r == pin))
                .unwrap_or(0);
            let (root, reference) = followers.remove(lead);
            // Without a pin on all bits, only the pins on the same bits
            // have a connection to each other.
            let (same, others): (Vec<_>, Vec<_>) = followers
                .into_iter()
                .partition(|(_, r)| reference == pin || *r == reference);
            for (follower, r) in &same {
                let next = if *r == reference {
                    root.clone()
                } else {
                    through(&nets, r, &root)
                };
                set_entry(schematic, follower, Some(next));
            }
            let refers_to_itself = !same.is_empty() && !is_driver(schematic, &lib_map, &root);
            set_entry(schematic, &root, refers_to_itself.then(|| root.clone()));
            followers = others;
        }
    }
    set_entry(schematic, &pin, None);

    // The alias is the name of the net, and not of this pin.
    if rest.len() > 1
        && !rest.iter().any(|m| schematic.aliases.contains_key(m))
        && let Some(alias) = schematic.aliases.remove(&pin)
    {
        schematic.set_alias(rest[0].clone(), alias);
    }
    // A root that refers to itself, with no other pin, has no connection.
    if let [last] = rest.as_slice()
        && entry(schematic, last) == Some(last)
    {
        set_entry(schematic, last, None);
    }
    true
}

fn lib_map(library: &[ModuleDef]) -> HashMap<&str, &ModuleDef> {
    library.iter().map(|m| (m.name.as_str(), m)).collect()
}

fn entry<'a>(schematic: &'a Schematic, pin: &NetRef) -> Option<&'a NetRef> {
    let NetRef::InstancePort(instance, port) = pin else {
        return None;
    };
    schematic
        .get_instance(instance)?
        .port_map
        .get(port)?
        .as_ref()
}

fn set_entry(schematic: &mut Schematic, pin: &NetRef, target: Option<NetRef>) {
    if let NetRef::InstancePort(instance, port) = pin
        && let Some(inst) = schematic.get_instance_mut(instance)
        && (target.is_some() || inst.port_map.contains_key(port))
    {
        inst.port_map.insert(port.clone(), target);
    }
}

/// An instance output or inout pin, or a top-level input or inout port.
fn is_driver(schematic: &Schematic, lib_map: &HashMap<&str, &ModuleDef>, pin: &NetRef) -> bool {
    let is_top = matches!(pin, NetRef::TopPort(_));
    match pin_direction(schematic, lib_map, pin) {
        Some(Direction::InOut) => true,
        Some(Direction::In) => is_top,
        Some(Direction::Out) => !is_top,
        None => false,
    }
}

/// The drivers that validation counts: an inout pin can share a net.
fn hard_drivers(
    schematic: &Schematic,
    lib_map: &HashMap<&str, &ModuleDef>,
    net: Option<&Net>,
    pin: &NetRef,
) -> Vec<NetRef> {
    net.map_or_else(|| vec![pin.base()], |n| n.members.clone())
        .into_iter()
        .filter(|m| {
            is_driver(schematic, lib_map, m)
                && pin_direction(schematic, lib_map, m) != Some(Direction::InOut)
        })
        .collect()
}

/// True for a reference to a pin that the design does not have. An instance
/// with a module that is not in the library keeps its pins.
fn is_gone(schematic: &Schematic, lib_map: &HashMap<&str, &ModuleDef>, r: &NetRef) -> bool {
    match r.base() {
        NetRef::TopPort(name) => !schematic.top_ports.iter().any(|p| p.name == name),
        NetRef::InstancePort(instance, port) => match schematic.get_instance(&instance) {
            None => true,
            Some(inst) => lib_map
                .get(inst.module_ref.as_str())
                .is_some_and(|m| !m.ports.iter().any(|p| p.name == port)),
        },
        _ => false,
    }
}

/// Follow the entries from `pin` to a pin whose entry holds nothing: it is
/// empty, refers to a pin that is gone, or closes a loop. That entry can
/// take the net to another net. None when the entries end at a top-level
/// port or at the constant of another pin.
fn free_pin(
    schematic: &Schematic,
    lib_map: &HashMap<&str, &ModuleDef>,
    pin: &NetRef,
) -> Option<NetRef> {
    let mut at = pin.clone();
    let mut visited = HashSet::new();
    loop {
        if !matches!(at, NetRef::InstancePort(..)) {
            return None;
        }
        visited.insert(at.clone());
        match entry(schematic, &at) {
            None => return Some(at),
            Some(NetRef::Constant(_)) => return (at == *pin).then_some(at),
            Some(target) => {
                let next = target.base();
                if visited.contains(&next) || is_gone(schematic, lib_map, target) {
                    return Some(at);
                }
                at = next;
            }
        }
    }
}

/// The pins of a net that get the new reference. The free pin alone is
/// sufficient. On a net with no driver, each input pin refers to the new
/// pin directly, so that each wire starts at the driver.
fn pins_to_point(
    schematic: &Schematic,
    nets: &Nets,
    net: Option<&Net>,
    root: &NetRef,
) -> Vec<NetRef> {
    match net {
        Some(net)
            if net.drivers.is_empty()
                && !net.has_top
                && net
                    .members
                    .iter()
                    .all(|m| nets.bits(schematic, m).is_none()) =>
        {
            net.members.clone()
        }
        _ => vec![root.clone()],
    }
}

/// The reference that connects a pin to the net of `pin`. An input pin gives
/// its own entry, so that the new wire starts at the driver.
fn target_ref(schematic: &Schematic, lib_map: &HashMap<&str, &ModuleDef>, pin: &NetRef) -> NetRef {
    if is_driver(schematic, lib_map, &pin.base()) {
        return pin.clone();
    }
    match entry(schematic, pin) {
        Some(target)
            if !matches!(target, NetRef::Constant(_)) && !is_gone(schematic, lib_map, target) =>
        {
            target.clone()
        }
        _ => pin.clone(),
    }
}

/// `reference` names a pin that is on the net through `target`. Give the
/// reference to the same bits through `target` only.
fn through(nets: &Nets, reference: &NetRef, target: &NetRef) -> NetRef {
    let slice_of = |r: &NetRef| match r {
        NetRef::TopPortSlice(_, s) | NetRef::InstancePortSlice(_, _, s) => Some(s.clone()),
        _ => None,
    };
    let Some(slice) = slice_of(reference) else {
        return target.clone();
    };
    // Index numbers of the pin become index numbers of the target.
    let start = match slice_of(target) {
        Some(SliceExpr::Bit(i)) => i,
        Some(SliceExpr::Range { high, low }) => high.min(low),
        None => nets.lowest_index_of(target),
    };
    let by = start - nets.lowest_index_of(reference);
    let slice = match slice {
        SliceExpr::Bit(i) => SliceExpr::Bit(i + by),
        SliceExpr::Range { high, low } => SliceExpr::Range {
            high: high + by,
            low: low + by,
        },
    };
    match target.base() {
        NetRef::TopPort(name) => NetRef::TopPortSlice(name, slice),
        NetRef::InstancePort(instance, port) => NetRef::InstancePortSlice(instance, port, slice),
        other => other,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use proptest::prelude::*;

    fn library() -> Vec<ModuleDef> {
        let vector = PortType::StdLogicVector(Range {
            high: RangeExpr::Literal(7),
            low: RangeExpr::Literal(0),
            dir: RangeDir::Downto,
        });
        let port = |name: &str, direction, port_type: &PortType| PortDef {
            name: name.into(),
            direction,
            port_type: port_type.clone(),
            bundle: None,
        };
        vec![ModuleDef {
            name: "m".into(),
            generics: vec![],
            ports: vec![
                port("q", Direction::Out, &PortType::StdLogic),
                port("d", Direction::In, &PortType::StdLogic),
                port("e", Direction::In, &PortType::StdLogic),
                port("bus", Direction::Out, &vector),
            ],
            source_path: "m.vhd".into(),
            source_hash: 0,
            dependencies: Vec::new(),
        }]
    }

    fn design() -> Schematic {
        let mut s = Schematic::new("top", Language::Vhdl);
        for name in ["a", "b", "c", "f"] {
            s.add_instance(name, "m").unwrap();
        }
        for (name, direction) in [
            ("i", Direction::In),
            ("o", Direction::Out),
            ("p", Direction::Out),
        ] {
            s.top_ports.push(PortDef {
                name: name.into(),
                direction,
                port_type: PortType::StdLogic,
                bundle: None,
            });
        }
        s
    }

    fn r(key: &str) -> NetRef {
        NetRef::from_key(key).unwrap()
    }

    fn join(s: &mut Schematic, load: &str, driver: &str) -> Result<bool, String> {
        join_nets(s, &library(), &r(load), &r(driver))
    }

    /// The members of the net of a pin, as keys.
    fn net(s: &Schematic, pin: &str) -> Vec<String> {
        resolve_nets(s, &library())
            .net_for(&r(pin))
            .map(|n| n.members.iter().map(NetRef::to_key).collect())
            .unwrap_or_default()
    }

    #[test]
    fn a_connection_to_a_pin_with_a_net_takes_the_net_along() {
        // The output drives a top-level port and a load. Its one entry is
        // in use, so the entry of the other net must make the connection.
        let mut s = design();
        join(&mut s, "a.q", "top:o").unwrap();
        join(&mut s, "b.d", "a.q").unwrap();
        join(&mut s, "c.e", "c.d").unwrap();
        assert_eq!(join(&mut s, "b.d", "c.d"), Ok(true));
        assert_eq!(net(&s, "a.q"), ["a.q", "b.d", "c.d", "c.e", "top:o"]);
        assert_eq!(join(&mut s, "c.e", "a.q"), Ok(false));
    }

    #[test]
    fn a_second_driver_and_a_second_top_level_port_change_nothing() {
        let mut s = design();
        join(&mut s, "a.q", "top:o").unwrap();
        join(&mut s, "b.d", "a.q").unwrap();
        let before = serde_json::to_value(&s).unwrap();
        for (load, driver) in [("b.d", "c.q"), ("b.d", "top:i"), ("a.q", "top:p")] {
            let error = join(&mut s, load, driver).unwrap_err();
            assert!(error.contains("disconnect one first"), "{error}");
            assert_eq!(serde_json::to_value(&s).unwrap(), before);
        }
    }

    #[test]
    fn a_pin_on_a_bit_of_a_bus_shares_that_bit() {
        let mut s = design();
        s.set_port_map_entry("b", "d", Some(r("a.bus[3]"))).unwrap();
        join(&mut s, "c.d", "b.d").unwrap();
        assert_eq!(entry(&s, &r("c.d")), Some(&r("a.bus[3]")));
        // The driver of the bus goes: the two pins of the bit stay together.
        s.set_port_map_entry("c", "e", Some(r("a.bus[4]"))).unwrap();
        assert!(detach_pin(&mut s, &library(), &r("a.bus")));
        assert_eq!(net(&s, "b.d"), ["b.d", "c.d"]);
        assert!(net(&s, "c.e").is_empty());
    }

    #[test]
    fn a_pin_leaves_its_net_and_the_other_pins_stay() {
        // A chain, a root with loads, and a top-level port.
        for (pin, rest) in [
            ("a.q", vec!["b.d", "c.d", "c.e", "top:o"]),
            ("b.d", vec!["a.q", "c.d", "c.e", "top:o"]),
            ("top:o", vec!["a.q", "b.d", "c.d", "c.e"]),
        ] {
            let mut s = design();
            s.set_port_map_entry("a", "q", Some(r("top:o"))).unwrap();
            s.set_port_map_entry("b", "d", Some(r("a.q"))).unwrap();
            s.set_port_map_entry("c", "d", Some(r("b.d"))).unwrap();
            s.set_port_map_entry("c", "e", Some(r("top:o"))).unwrap();
            s.set_alias(r("a.q"), "data");
            assert!(detach_pin(&mut s, &library(), &r(pin)));
            assert_eq!(net(&s, rest[0]), rest, "without {pin}");
            assert!(!net(&s, pin).contains(&rest[0].to_string()));
            let nets = resolve_nets(&s, &library());
            assert_eq!(nets.net_for(&r(rest[0])).unwrap().aliases(&s), ["data"]);
            assert!(!detach_pin(&mut s, &library(), &r(pin)));
        }
    }

    const PINS: [&str; 15] = [
        "a.q", "a.d", "a.e", "b.q", "b.d", "b.e", "c.q", "c.d", "c.e", "f.d", "f.e", "top:i",
        "top:o", "top:p", "a.bus[3]",
    ];

    /// The pairs of pins that carry the same bits of one net.
    fn connected(s: &Schematic) -> HashSet<(String, String)> {
        let nets = resolve_nets(s, &library());
        let mut out = HashSet::new();
        for net in &nets.nets {
            for a in &net.members {
                for b in &net.members {
                    if a != b && nets.bits(s, a) == nets.bits(s, b) {
                        out.insert((a.to_key(), b.to_key()));
                    }
                }
            }
        }
        out
    }

    proptest! {
        /// From each design, also one with chains, loops and bits of a bus:
        /// a join separates no pins, and a pin that leaves its net
        /// separates no other pins.
        #[test]
        fn no_other_pin_loses_a_connection(
            entries in prop::collection::vec((0..11usize, 0..PINS.len()), 0..12),
            joins in prop::collection::vec((0..14usize, 0..PINS.len()), 0..12),
            leaves in 0..14usize,
        ) {
            let mut s = design();
            for (pin, target) in entries {
                set_entry(&mut s, &r(PINS[pin]), Some(r(PINS[target])));
            }
            for (load, driver) in joins {
                let before = connected(&s);
                if load != driver && join(&mut s, PINS[load], PINS[driver]).is_ok() {
                    prop_assert!(before.is_subset(&connected(&s)));
                    let nets = resolve_nets(&s, &library());
                    let (a, b) = (r(PINS[load]), r(PINS[driver]));
                    prop_assert!(nets.net_for(&a).unwrap().members.contains(&b.base()));
                    prop_assert_eq!(nets.bits(&s, &a), nets.bits(&s, &b));
                } else {
                    prop_assert_eq!(before, connected(&s));
                }
            }
            let pin = PINS[leaves].to_string();
            let mut before = connected(&s);
            before.retain(|(a, b)| *a != pin && *b != pin);
            detach_pin(&mut s, &library(), &r(&pin));
            let after = connected(&s);
            prop_assert!(before.is_subset(&after));
            prop_assert!(!after.iter().any(|(a, _)| *a == pin));
        }
    }
}
