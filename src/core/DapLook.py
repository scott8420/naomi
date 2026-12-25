# What Naomi reads out of a program that stands still. It runs inside gdb, 14 or
# later: core/DapLook.cpp sends it there and reads what it prints, one line of JSON.
#
# gdb's own DAP answers can't be used for this: they list all children of a value
# before saying how many there are, and a std::vector that isn't made yet claims
# billions. Here everything has a limit: of children, of text, and of time. Nothing
# is written into the program, and none of its functions is called.
import gdb, itertools, json, sys, time

class NaomiLook:
    MOST_ROWS = 400                      # in a function
    SECONDS = 1.5

    def __init__(self, ask):
        self.open = ask["open"]          # path -> how many children are wanted
        self.watches = ask["watches"]
        self.end = time.monotonic() + self.SECONDS

    # ── one value ──
    @staticmethod
    def plain(v):                        # what a reference is to
        if v.type.strip_typedefs().code in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF):
            return v.referenced_value()
        return v

    @staticmethod
    def why(e):
        s = str(e)
        if s.startswith('No symbol "'):
            return "there is no " + s.split('"')[1] + " here"
        if "may-call-functions" in s:
            return "it would call a function of the program, and a watch only looks"
        if "not allowed" in s or "may-write" in s or "Writing to" in s:
            return "it would change the program, and a watch only looks"
        return s

    def text(self, v):
        v = self.plain(v)
        if v.is_optimized_out:
            return "optimized away"
        try:
            return v.format_string(max_elements=100, max_depth=2, repeat_threshold=10, pretty_structs=False, pretty_arrays=False,
                                  array_indexes=False, static_members=False, symbols=True)
        except gdb.error as e:
            if "max-value-size" in str(e):
                return "{...}"
            raise

    def kids(self, v):                   # (name, value) one by one, or None
        v = self.plain(v)
        t = v.type.strip_typedefs()
        printer = gdb.default_visualizer(v)
        if printer is not None:
            hint = printer.display_hint() if hasattr(printer, "display_hint") else None
            if hint == "string" or not hasattr(printer, "children"):
                return None
            kids = printer.children()
            return None if kids is None else self.pairs(iter(kids)) if hint == "map" else iter(kids)
        if t.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
            return self.fields(v, t)
        if t.code == gdb.TYPE_CODE_ARRAY:
            low, high = t.range()
            return (("[%d]" % i, v[i]) for i in range(low, high + 1))
        if t.code == gdb.TYPE_CODE_PTR:
            to = t.target().strip_typedefs()
            if to.code in (gdb.TYPE_CODE_VOID, gdb.TYPE_CODE_FUNC, gdb.TYPE_CODE_CHAR) or int(v) == 0 or (to.code == gdb.TYPE_CODE_INT and to.sizeof == 1):
                return None
            try:                         # a Shape* may be to a Circle
                if v.dynamic_type != v.type:
                    v = v.cast(v.dynamic_type)
            except Exception:
                pass
            there = v.dereference()
            inside = self.kids(there) if to.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION) else None
            return iter([("*", there)]) if inside is None else inside
        return None

    def fields(self, v, t):
        for f in t.fields():
            if not hasattr(f, "bitpos") or f.artificial or (f.name or "").startswith("_vptr"):
                continue
            if f.is_base_class:
                if self.has_kids(v[f]):
                    yield f.name, v[f]
            elif f.name:
                yield f.name, v[f]
            else:                        # an anonymous union: its fields are ours
                yield from self.kids(v[f]) or ()

    def pairs(self, kids):               # of a map: key, value, key, value
        for _, key in kids:
            value = next(kids, None)
            if value is None:
                return
            yield "[" + self.short(key) + "]", value[1]

    def short(self, key):
        try:
            return self.text(key if isinstance(key, gdb.Value) else gdb.Value(key))[:80]
        except Exception:
            return "?"

    def has_kids(self, v):
        try:
            kids = self.kids(v)
            return kids is not None and next(kids, None) is not None
        except Exception:
            return False

    # ── one row ──
    def node(self, name, path, get, kind=None):
        n = {"n": name, "p": path}
        if kind:
            n["s"] = kind
        try:
            if time.monotonic() > self.end:
                n.update(v="gdb takes too long to read this", e=1)
                return n
            v = get()
            if not isinstance(v, gdb.Value):
                v = gdb.Value(v)
            n["t"] = str(v.type)
            n["v"] = self.text(v)[:500]
        except Exception as e:
            n.update(v=self.why(e)[:200], e=1)
            return n
        if self.has_kids(v):
            n["k"] = 1
            if path in self.open:
                n["c"] = self.children(n, path, v, self.open[path])
        return n

    def children(self, n, path, v, most):
        out, seen = [], {}
        try:
            for i, (name, value) in enumerate(itertools.islice(self.kids(v), most + 1)):
                if i == most or time.monotonic() > self.end:
                    n["m"] = 1
                    break
                name = str(name)
                seen[name] = seen.get(name, 0) + 1
                if seen[name] > 1:
                    name += " #%d" % seen[name]
                out.append(self.node(name, path + "\x1f" + name, lambda value=value: value))
        except Exception as e:
            out.append({"n": "", "p": path + "\x1f", "v": self.why(e)[:200], "e": 1})
        return out

    # ── what there is here ──
    def symbols(self, frame):            # the innermost first
        try:
            block = frame.block()
        except RuntimeError:
            return
        while block is not None and not block.is_global and not block.is_static:
            for s in block:
                if (s.is_argument or s.is_variable) and not s.name.startswith(("__for_", "_ZDC")):
                    yield s
            if block.function is not None:
                return
            block = block.superblock

    def here(self, frame):
        sal = frame.find_sal()
        file = sal.symtab.filename if sal.symtab else None
        rows, names = [], {}
        for s in self.symbols(frame):
            names[s.name] = names.get(s.name, 0) + 1
            shown = s.name if names[s.name] == 1 else s.name + " (outer)" if names[s.name] == 2 else s.name + " (outer %d)" % (names[s.name] - 1)
            rows.append((not s.is_argument, s.line, len(rows), shown, s))
            if len(rows) >= self.MOST_ROWS:
                break
        rows.sort(key=lambda r: r[:3])
        for _, _, _, shown, s in rows:
            if s.name == "__closure":    # a lambda: what it has caught, if the compiler doesn't say it by name
                try:
                    for name, value in self.kids(s.value(frame)) or ():
                        name = name[2:] if name.startswith("__") else name
                        if name not in names:
                            yield self.node(name, name, lambda value=value: value)
                except Exception:
                    pass
            elif not s.is_argument and s.addr_class != gdb.SYMBOL_LOC_STATIC and s.symtab.filename == file and s.line > sal.line:
                yield {"n": shown, "p": shown, "t": str(s.type), "s": "late"}
            else:
                yield self.node(shown, shown, lambda s=s: s.value(frame))

    def returned(self, frame):           # by the function just stepped out of
        try:
            v = sys.modules["gdb.dap.scopes"]._last_return_value
            if v is not None and frame == gdb.newest_frame():
                yield self.node("returned", "\x1freturned", lambda: v, "returned")
        except Exception:
            pass

    def look(self):
        frame = gdb.selected_frame()
        rows = [self.node(w, "\x1fwatch\x1f" + w, lambda w=w: gdb.parse_and_eval(w), "watch") for w in self.watches]
        rows += self.returned(frame)
        try:
            rows += self.here(frame)
        except Exception as e:
            rows.append({"n": "", "p": "\x1f", "v": self.why(e)[:200], "e": 1})
        return rows

def naomi_look(ask):
    try:
        with gdb.with_parameter("may-write-memory", "off"), gdb.with_parameter("may-call-functions", "off"), \
             gdb.with_parameter("print null-stop", "on"):
            rows = NaomiLook(json.loads(bytes.fromhex(ask).decode())).look()
    finally:
        try:
            gdb.newest_frame().select()
        except Exception:
            pass
    # A name can hold bytes that are no text.
    print("\nnaomi:" + json.dumps(json.loads(json.dumps(rows, ensure_ascii=False).encode("utf-8", "replace"))))
