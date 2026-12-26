use hy_core::*;
use hy_core::value::{Array, Waveform, Quantity};
use hy_protocol::*;
use std::collections::BTreeMap;
use std::sync::Arc;

fn hex(b: &[u8]) -> String { b.iter().map(|x| format!("{x:02x}")).collect::<Vec<_>>().join("") }
fn show<T: serde::Serialize>(name: &str, v: &T) { println!("{name}: {}", hex(&encode(v))); }

fn main() {
    show("Hello", &ClientMsg::Hello(Hello { protocol: 5, client: "ed".into(), token: Some("t".into()), role: Role::Editor }));
    show("Hello-notoken-viewer", &ClientMsg::Hello(Hello { protocol: 5, client: "ed".into(), token: None, role: Role::Viewer }));
    show("Request-CreateNode", &ClientMsg::Request { id: 7, req: Request::CreateNode { text: "metro 100".into(), pos: [40.0, 0.5] } });
    show("Request-Undo", &ClientMsg::Request { id: 300, req: Request::Undo });
    show("Request-SendValue", &ClientMsg::Request { id: 1, req: Request::SendValue { to: PortRef::new(NodeId(1), 0), value: Value::list([Value::symbol("set"), Value::Float(0.5)]) } });
    show("Request-SetAttr-none", &ClientMsg::Request { id: 2, req: Request::SetAttr { node: NodeId(3), name: "min".into(), value: None } });
    show("Request-MoveNodes", &ClientMsg::Request { id: 2, req: Request::MoveNodes { moves: vec![(NodeId(200), [1.0, -2.0])] } });
    show("Subscribe", &ClientMsg::Subscribe { sub: 1, outlet: PortRef::new(NodeId(2), 1), max_rate_hz: 15.0 });
    show("Unsubscribe", &ClientMsg::Unsubscribe { sub: 1 });
    show("Reply-Ok", &ServerMsg::Reply { id: 7, result: Response::Ok });
    show("Reply-Error", &ServerMsg::Reply { id: 7, result: Response::Error("no".into()) });
    show("Reply-Created", &ServerMsg::Reply { id: 7, result: Response::Created(NodeId(5)) });
    show("Rejected", &ServerMsg::Rejected { reason: "x".into() });
    show("Lock", &ServerMsg::Lock { editor: Some("a".into()), you: Role::Viewer });
    show("Log", &ServerMsg::Log { node: Some(NodeId(9)), text: "hi".into() });
    show("NodeStatus", &ServerMsg::NodeStatus { node: NodeId(1), error: Some("bad".into()) });
    let mut m = BTreeMap::new();
    m.insert(Symbol::new("k"), Value::Int(-1));
    let vals: Vec<(&str, Value)> = vec![
        ("Bang", Value::Bang), ("Bool", Value::Bool(true)), ("Int-1", Value::Int(-1)), ("Int300", Value::Int(300)),
        ("Float1.5", Value::Float(1.5)), ("Quantity", Value::Quantity(Quantity { value: 2.0, unit: Symbol::new("V") })),
        ("Symbol", Value::symbol("ab")), ("String", Value::string("ab")),
        ("List", Value::list([Value::Int(1), Value::Bang])), ("Dict", Value::Dict(Arc::new(m))),
        ("ArrayF64", Value::Array(Array::F64(Arc::from(vec![1.0f64, 2.0])))),
        ("ArrayF32", Value::Array(Array::F32(Arc::from(vec![0.5f32])))),
        ("ArrayI64", Value::Array(Array::I64(Arc::from(vec![-2i64])))),
        ("ArrayU8", Value::Array(Array::U8(Arc::from(vec![1u8, 2, 3])))),
        ("ArrayBool", Value::Array(Array::Bool(Arc::from(vec![true, false])))),
        ("Waveform", Value::Waveform(Arc::new(Waveform { t0: Timestamp(1000), dt: 0.001, unit: Some(Symbol::new("V")), samples: Array::F64(Arc::from(vec![0.0f64])) }))),
        ("Bytes", Value::Bytes(Arc::from(vec![9u8, 8]))),
        ("Timestamp", Value::Timestamp(Timestamp(-5))),
        ("Error", Value::error("e")),
    ];
    for (n, v) in &vals { show(&format!("Value-{n}"), v); }
    show("UiStates", &ServerMsg::UiStates(vec![(NodeId(4), Value::Float(0.25))]));
    show("Values", &ServerMsg::Values(vec![(1, Value::Int(2))]));
    let ports = Ports::new().hot("in", PortType::Any, "").cold("r", PortType::Float, "d").outlet("out", PortType::Bang, "");
    let nv = NodeView { id: NodeId(1), ty: "metro".into(), text: "metro 100".into(), pos: [40.0, 40.0], ports: ports.clone(), error: None, status: Some("ok".into()),
        args: vec![Value::Int(100)], attrs: BTreeMap::from([("autostart".to_string(), Value::Bool(true))]), widget: None,
        panel: Some(PanelPlacement { pos: [10.0, 10.0], size: [160.0, 40.0] }) };
    show("NodeView", &nv);
    let snap = Snapshot { revision: 3, doc: DocInfo { path: Some("a.hyp".into()), name: "demo".into(), dirty: true, can_undo: true, can_redo: false },
        scope: vec![ScopeStep { node: NodeId(7), name: "p".into() }], nodes: vec![nv.clone()],
        connections: vec![Connection { from: PortRef::new(NodeId(1), 0), to: PortRef::new(NodeId(2), 0), order: 0 }] };
    show("Snapshot", &ServerMsg::Snapshot(snap.clone()));
    show("Diff", &ServerMsg::Diff(Diff { revision: 4, doc: None, upserted: vec![], removed: vec![NodeId(2)], connections: Some(vec![]) }));
    show("NodeTypes", &ServerMsg::NodeTypes(vec![NodeDoc::new("metro", "time", "d").alias("m").args("<ms>")]));
    show("Welcome", &ServerMsg::Welcome(Box::new(Welcome { engine_version: "0.1.0".into(), session: 42, role: Role::Editor, editor: None,
        node_types: vec![NodeDoc::new("a", "b", "c")], snapshot: Snapshot::default(), ui_states: vec![], viewers_control: true })));
}
