package llvm;

import llvm.integers.Int64;

@:llvm.struct
@:publicFields
private class DynObjEntry {
	var key:String;
	var value:Dynamic;
}

@:llvm.raw
@:allow(llvm)
class DynObj {
	var vtable:llvm.Ptr<Int64>;
	var nkeys:Int;
	var entries:Slice<DynObjEntry>;

	public function new() {
		entries = new Slice(16);
	}
}

function __dynobj_alloc():llvm.DynObj {
	return null;
}

@:keep
// @:native("__dynobj_read_field_hashed")
function __dynobj_read_field_hashed(ptr:llvm.DynObj, hash:Int, name:String):Dynamic {
	var table = ptr.entries;
	var idx = hash % table.length();
	while (table[idx].key != null) {
		if (table[idx].key == name) {
			return table[idx].value;
		}

		idx++;
		if (idx >= table.length()) {
			idx = 0;
		}
	}

	return null;
}

function __dynobj_expand(obj: llvm.DynObj) {
    var new_capacity = obj.entries.length() * 2;
	if (new_capacity < obj.entries.length()) {
        throw "oom (capacity overflow)";
    }

    var new_entries = new Slice(new_capacity);

    for (i in 0...obj.entries.length()) {
        if (obj.entries[i].key != null) {
            __table_set(new_entries, obj.entries[i].key, obj.entries[i].value);
        }
    }

    obj.entries = new_entries;
}

function __table_set(table: Slice<DynObjEntry>, key: String, value: Dynamic): Bool {
    var hash = @:privateAccess key.hash();
    var idx = hash % table.length();

	while (table[idx].key != null) {
		if (table[idx].key == key) {
            table[idx].value = value;
			return false;
		}

		idx++;
		if (idx >= table.length()) {
			idx = 0;
		}
	}

    // no existing entry, table[idx] is an empty entry

    table[idx].key = key;
    table[idx].value = value;

    return true;
}

function __dynobj_write_field_hashed(ptr:llvm.DynObj, hash:Int, name:String, value:Dynamic):Void {
    var table = ptr.entries;
    if (ptr.nkeys * 2 >= table.length()) {
        __dynobj_expand(ptr);
    }

    if (__table_set(table, name, value)) {
        ptr.nkeys++;
    }
}
