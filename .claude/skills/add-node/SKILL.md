---
name: add-node
description: Add a new node type to Hydridae's standard library (src/nodes_std) or change the ports, arguments or behaviour of an existing one. Use for any request like "make a node that…". For hardware and network nodes use add-device.
---

# Add or change a standard node

First check that it is needed: `grep -n '^### ' docs/nodes.md` lists every node. A one-off computation is an `expr`, `formula` or `py` node, not a new type. An OpenCV operation is a row in `src/cv/ops_table.cpp`.

## 1. Pick the file

`docs/internals/05-nodes.md` §2 maps families to files in `src/nodes_std/`. Read one existing node of that family as the model, for example `sed -n '/^void register_csv/,$p' src/nodes_std/csv.cpp` for the registration. A new family is a new `.cpp`: add it to `SOURCES` in `src/nodes_std/CMakeLists.txt`, declare `register_<family>` in `nodes_std.hpp`, call it in `nodes_std.cpp`.

## 2. Write it

```cpp
class Twice final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override
    {
        const Value *v = ctx.input(0);
        if (const auto x = v ? v->as_f64() : std::nullopt)
            ctx.emit(0, Value::from(*x * 2));
    }
};

r.add(NodeDoc("twice", "math", "Doubles a number."),
      [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
          return Instance::make<Twice>(Ports()
                                           .hot("in", PortType::Number, "a number")
                                           .outlet("out", PortType::Float, "twice the number"));
      });
```

Arguments: `.with_args("<ms> [@autostart]")` on the `NodeDoc`, and name the lambda's parameters (`args`, `attrs`). For other helpers see the neighbouring node and `src/engine/include/hy/engine/{node,ctx}.hpp`.

- By default an inlet is stored and a hot one calls `fire`. Override `on_input` for control words (`reset`, `open path`, …).
- Never block. Time: `ctx.schedule_in` / `on_timer`, never the wall clock, so tests on the virtual clock work.
- Several outlets: emit from right to left, as the other nodes do.
- A wrong argument is `std::unexpected("…")` from the factory; a wrong value is `ctx.error(…)`, later `ctx.clear_error()`. Text: ``expected X, got `value` `` (`quoted()` in `common.hpp`).
- `on_attr` returns true for an attribute applied in place; otherwise the node is recreated. State that must survive that: `save_state` / `load_state`.
- The description in `NodeDoc` is the user's reference: say what comes in, what goes out, the arguments, the attributes.
- A node drawn as a widget (`ui_state`, `on_ui`) also needs drawing in `src/editor_widgets/`: 05 §5 and 06 §7.

## 3. Test it

In the family's file in `src/nodes_std/tests/`, with `Harness` (virtual clock, `hy/engine/testing.hpp`):

```cpp
using namespace hy::nodes_std;  // make_registry
hy::testing::Harness h(make_registry());
const NodeId n = h.add("twice");
auto out = h.probe(n, 0);
h.send(n, 0, Value::from(2.5));
REQUIRE(out.values() == std::vector<Value>{Value::from(5.0)});
```

Cover the usual case, a wrong value, arguments, and time if there is any (`h.advance_ms`).

## 4. Finish

```bash
cmake --build --preset dev 2>&1 | tail -20
ctest --preset dev -R 'nodes_std|hyd' 2>&1 | tail -20
make docs          # docs/nodes.md and examples/help/<node>.hyp
```

- Check the generated help patch: `build/dev/bin/hyd check examples/help/<node>.hyp`. If the default inputs do not suit the node, see `src/engine/tests/docs_test.cpp` for how they are chosen.
- The page of the user guide: write the text in `docs/node_texts/<category>.md` (the format is at the top of `docs/tools/build_nodes.py`; every attribute needs a line), then `make guide-node-shots NODES="<node>"`, look at the picture, and `make guide-nodes`. `hyd.guide` fails without them.
- Write the example `examples/nodes/<node>.hyp` (`F1` in the editor shows it): a `note` with what it does and, under "In the log:", the lines it prints as "- `…`". `make guide-check` compares them.
- Add the node to the map in 05 §2, and to 05 §4 whatever the reference does not say (order, limits, exact error texts). Then `make docs-index`.
- `make fmt`, then `make check`.

Renaming a node or changing its ports breaks saved patches: keep the old name as an alias (`Registry` supports aliases) unless the owner says otherwise.
