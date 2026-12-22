//! Reliable, session-local vehicle geometry. A network entity owns the only stored copy.
//! Each negotiated peer remembers dirty vehicle IDs, never a backlog of old point arrays.

use super::{combat::Bucket, Core, Entity, Player, OWNER_REACH};
use std::collections::{BTreeMap, BTreeSet};
use vimp_proto::{blob, read_appearance, ENTITY_VEHICLE, NODE_APPEARANCE};

const RATE: f64 = 8.0;
const BURST: f64 = 16.0;

pub(super) struct Snapshot {
    revision: u32,
    shape: Box<[u8]>,
}

pub(super) struct Sync {
    writes: Bucket,
    pub(super) pending: BTreeSet<u16>,
    cursor: u16,
}

impl Player {
    pub(super) fn hello_deformation(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        super::push_blob(&mut self.tx, blob::KIND_HELLO_DEFORMATION, &[]);
        // The entity and its ordinary nodes may have arrived before negotiation finished.
        let pending = entities.iter().filter_map(|(&net, e)| {
            (e.deformation.is_some() && e.bucket == self.bucket && (e.owner == id || self.sees.contains(&net)))
                .then_some(net)
        }).collect();
        self.deformation = Some(Sync { writes: Bucket::new(BURST), pending, cursor: 0 });
    }

    pub(super) fn queue_deformation(&mut self, net: u16) {
        if let Some(sync) = &mut self.deformation {
            sync.pending.insert(net);
        }
    }

    pub(super) fn send_deformations(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        let Some(sync) = &mut self.deformation else { return };
        // Never put geometry behind a bulk file. GONE can overtake a bulk blob. Queue a
        // whole shape together on the ordinary lane, after OWNER and before a later GONE.
        // Round-robin so a frequently dented low ID cannot starve the rest of the scope.
        while !sync.pending.is_empty() && self.tx.bulk_waiting() == 0 && self.tx.unacked() < 32 {
            let net = sync.pending.range(sync.cursor..).next().or_else(|| sync.pending.first()).copied().unwrap();
            sync.pending.remove(&net);
            sync.cursor = net.wrapping_add(1);
            let Some(e) = entities.get(&net) else { continue };
            if self.bucket != e.bucket || (id != e.owner && !self.sees.contains(&net)) {
                continue;
            }
            let Some(snapshot) = &e.deformation else { continue };
            let body = blob::deformation(net, e.epoch, snapshot.revision, &snapshot.shape);
            for item in blob::split(blob::KIND_DEFORMATION, &body) {
                self.tx.push(item);
            }
        }
    }
}

impl Core {
    pub(super) fn on_deformation(&mut self, id: u16, body: &[u8]) {
        let Some(p) = self.players.get_mut(&id) else { return };
        let Some(sync) = &mut p.deformation else { return };
        if !sync.writes.take(self.now, RATE, BURST) {
            return;
        }
        let Some(report) = blob::read_deformation(body) else { return };
        let net = report.net;
        let Some((_, player)) = self.entities.get(&id).and_then(|e| e.pose) else { return };
        let Some(e) = self.entities.get_mut(&net) else { return };
        if e.kind != ENTITY_VEHICLE || e.owner != id || e.epoch != report.epoch || p.bucket != e.bucket {
            return;
        }
        if !e.pose.is_some_and(|(_, pose)| player.dist2(&pose) <= OWNER_REACH * OWNER_REACH)
            || e.nodes.get(&NODE_APPEARANCE).and_then(|(_, data)| read_appearance(data)).map(|a| a.0) != Some(report.model)
        {
            return;
        }
        let current = e.deformation.as_ref().map_or(0, |d| d.revision);
        if report.revision != current.wrapping_add(1).max(1) {
            // Repeat the accepted shape to a sender that missed its echo or a handover.
            if current != 0 {
                p.queue_deformation(net);
            }
            return;
        }
        e.deformation = Some(Snapshot { revision: report.revision, shape: report.shape.into() });
        p.queue_deformation(net);
        for viewer in self.seers_of(net) {
            if let Some(peer) = self.players.get_mut(&viewer) {
                peer.queue_deformation(net);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Config;
    use vimp_proto::{appearance, Item, Msg, Pose, VERSION};

    fn input(kind: u8, data: Vec<u8>) -> Item {
        Item::Blob { kind, more: false, data }
    }

    fn setup() -> (Core, u16, u16, u16) {
        let mut core = Core::new(Config::default());
        for port in [1, 2] {
            let hello = Msg::Hello { version: VERSION, name: format!("P{port}") };
            core.on_datagram(([127, 0, 0, 1], port).into(), &hello.encode(), 0);
        }
        let ids = core.player_ids();
        let (a, b) = (ids[0], ids[1]);
        core.on_item(a, Item::Claim { local: 1, kind: ENTITY_VEHICLE });
        let (&net, _) = core.entities.iter().find(|(_, e)| e.kind == ENTITY_VEHICLE).unwrap();
        core.on_item(a, Item::Node { net, node: NODE_APPEARANCE, version: 1, data: appearance(7, 0) });
        for e in core.entities.values_mut() {
            e.pose = Some((0, Pose::default()));
        }
        (core, a, b, net)
    }

    fn hello(core: &mut Core, id: u16) {
        core.on_item(id, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(id, input(blob::KIND_HELLO_DEFORMATION, vec![]));
    }

    fn shape(model: u64, dent: Option<f32>) -> Vec<u8> {
        let mut bytes = b"VDF1".to_vec();
        bytes.extend_from_slice(&1794606036u32.to_le_bytes());
        bytes.extend_from_slice(&model.to_le_bytes());
        let count = u32::from(dent.is_some()).to_le_bytes();
        bytes.extend_from_slice(&count.repeat(2));
        if let Some(x) = dent {
            bytes.extend_from_slice(&0u16.to_le_bytes());
            bytes.extend_from_slice(&x.to_le_bytes().repeat(3));
        }
        bytes
    }

    fn proposal(net: u16, epoch: u16, rev: u32) -> Item {
        input(blob::KIND_DEFORMATION, blob::deformation(net, epoch, rev, &shape(7, Some(1.0))))
    }

    #[test]
    fn deformation_checks_handshake_role_reach_model_and_revision() {
        let (mut core, a, b, net) = setup();
        let first = proposal(net, 0, 1);
        core.on_item(a, input(blob::KIND_HELLO_DEFORMATION, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_DEFORMATION, vec![1]));
        core.on_item(a, first.clone());
        assert!(core.players[&a].deformation.is_none());
        assert!(core.entities[&net].deformation.is_none());
        hello(&mut core, a);
        hello(&mut core, b);
        core.on_item(b, first.clone());
        core.on_item(a, proposal(net, 1, 1));
        core.on_item(a, proposal(net, 0, 2));
        core.on_item(a, proposal(a, 0, 1));
        assert!(core.entities[&a].deformation.is_none());
        core.on_item(a, input(blob::KIND_DEFORMATION, blob::deformation(net, 0, 1, &shape(8, Some(1.0)))));
        core.set_entity_routing_bucket(net, 3);
        core.on_item(a, first.clone());
        core.set_entity_routing_bucket(net, 0);
        core.entities.get_mut(&net).unwrap().pose.as_mut().unwrap().1.pos[0] = OWNER_REACH + 1.0;
        core.on_item(a, first.clone());
        assert!(core.entities[&net].deformation.is_none());
        core.entities.get_mut(&net).unwrap().pose = Some((0, Pose::default()));
        core.on_item(a, first);
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().revision, 1);
        core.hand_over(net, b, blob::OWNER_DRIVER);
        core.on_item(b, proposal(net, 0, 2));
        core.on_item(a, proposal(net, 1, 2));
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().revision, 1);
        let clean = shape(7, None);
        core.on_item(b, input(blob::KIND_DEFORMATION, blob::deformation(net, 1, 2, &clean)));
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().shape.as_ref(), clean);
        core.entities.get_mut(&net).unwrap().deformation.as_mut().unwrap().revision = u32::MAX;
        core.on_item(b, proposal(net, 1, 1));
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().revision, 1);
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 2, data: appearance(7, 55) });
        assert!(core.entities[&net].deformation.is_some());
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 3, data: appearance(9, 0) });
        assert!(core.entities[&net].deformation.is_none());
    }

    #[test]
    fn deformation_rate_limits_coalesces_and_forgets_congested_entities() {
        let (mut core, a, b, net) = setup();
        hello(&mut core, a);
        hello(&mut core, b);
        core.step(0);
        let observer = core.players.get_mut(&b).unwrap();
        observer.tx.bulk_bps = 1;
        observer.tx.push_bulk(blob::split(blob::KIND_FILE, &[1; 8000]));
        for revision in 1..=BURST as u32 + 1 {
            core.on_item(a, proposal(net, 0, revision));
        }
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().revision, BURST as u32);
        core.step(150);
        core.on_item(a, proposal(net, 0, BURST as u32 + 1));
        assert_eq!(core.entities[&net].deformation.as_ref().unwrap().revision, BURST as u32 + 1);
        let pending = |core: &Core, id| core.players[&id].deformation.as_ref().unwrap().pending.len();
        assert_eq!(pending(&core, b), 1);
        core.set_player_routing_bucket(b, 5);
        core.step(200);
        assert_eq!(pending(&core, b), 0);
        assert_eq!(pending(&core, a), 0);
        core.set_player_routing_bucket(b, 0);
        core.step(250);
        assert_eq!(pending(&core, b), 1);
        core.remove_entity(net);
        assert_eq!(pending(&core, b), 0);
    }
}
