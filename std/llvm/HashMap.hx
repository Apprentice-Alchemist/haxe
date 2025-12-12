package llvm;

private class Entry<K, T> {
	public var key:K = null;
	public var value:Dynamic = null;

	public function new(key:K, value:T) {
		this.key = key;
		this.value = value;
	}
}

class HashMap<K, T> implements haxe.Constraints.IMap<K, T> {
	private static inline final MAX_LOAD_FACTOR:Float = 2;

	var table: Slice<Entry<K, T>>;
	var numEntries:Int;
	var hashFn:(K) -> Int;

	public function new(hashFn:(K) -> Int):Void {
		table = new Slice(16);
		numEntries = 0;
		this.hashFn = hashFn;
	}

	function hash(key:K):Int {
		return hashFn(key) % table.length();
	}

	function resize(newCapacity:Int) {
		if (newCapacity < table.length()) {
			throw "oom (capacity overflow)";
		}

		var new_table = new Slice(newCapacity);

		for (i in 0...table.length()) {
			if (table[i].key != null) {
				__set(new_table, table[i].key, table[i].value);
			}
		}

		this.table = new_table;
	}

	inline function rebalance() {
		if (table.length() / numEntries > MAX_LOAD_FACTOR) {
			resize(table.length() * 2);
		}
	}

	private function __set(table: Slice<Entry<K, T>>, key: K, value: T): Bool {
		var hash = hash(key);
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

	public function set(key:K, value:T):Void {
		rebalance();
		if (__set(table, key, value)) {
			numEntries++;
		}
	}

	public function get(key:K):Null<T> {
		var hash = hash(key);
		var idx = hash % table.length();
		while (table[idx].key != null) {
			if (table[idx].key == key) {
				return table[idx].value;
			}

			idx++;
			if (idx >= table.length()) {
				idx = 0;
			}
		}

		return null;
	}

	public function exists(key:K):Bool {
		var hash = hash(key);
		var idx = hash % table.length();
		while (table[idx].key != null) {
			if (table[idx].key == key) {
				return true;
			}

			idx++;
			if (idx >= table.length()) {
				idx = 0;
			}
		}

		return false;
	}

	@:keep public function remove(key:K):Bool {
		var hash = hash(key);
		var idx = hash % table.length();
		while (table[idx].key != null) {
			if (table[idx].key == key) {
				table[idx].key = null; // TODO: tombstone!
				numEntries--;
				return true;
			}

			idx++;
			if (idx >= table.length()) {
				idx = 0;
			}
		}

		return false;
	}

	public inline function keys():Iterator<K> {
		throw "todo";
	}

	public inline function iterator():Iterator<T> {
		throw "todo";
	}

	@:runtime public inline function keyValueIterator():KeyValueIterator<K, T> {
		return new haxe.iterators.MapKeyValueIterator(this);
	}

	public function copy():HashMap<K, T> {
		var copied = new HashMap(hashFn);
		for (key in keys())
			copied.set(key, get(key));
		return copied;
	}

	public function toString():String {
		var s = new StringBuf();
		s.add("[");
		var it = keys();
		for (i in it) {
			s.add(Std.string(i));
			s.add(" => ");
			s.add(Std.string(get(i)));
			if (it.hasNext())
				s.add(", ");
		}
		s.add("]");
		return s.toString();
	}

	public function clear():Void {
		table = new Slice(16);
		numEntries = 0;
	}

	public function size():Int {
		return this.numEntries;
	}
}

// private class KeyIterator<K, T> {
// 	var table:Slice<Entry<K, T>>;
// 	var idx:Int;

// 	public inline function new(table:Slice<Entry<K, T>>) {
// 		this.table = table;
// 		this.idx = 0;
// 	}

// 	public inline function hasNext():Bool {
// 		return bucketIdx < buckets.length && head != null;
// 	}

// 	public inline function next():Null<K> {
// 		if (head == null) {
// 			head = buckets[bucketIdx++].head;
// 		}
// 		var v = head.key;
// 		head = head.next;
// 		return v;
// 	}
// }

// private class ValueIterator<K, T> {
// 	var buckets:Array<Bucket<K, T>>;
// 	var bucketIdx:Int;
// 	var head:Null<Entry<K, T>>;

// 	public inline function new(buckets:Array<Bucket<K, T>>) {
// 		this.buckets = buckets;
// 		bucketIdx = 0;
// 		head = null;
// 	}

// 	public inline function hasNext():Bool {
// 		return bucketIdx < buckets.length && head != null;
// 	}

// 	public inline function next():Null<T> {
// 		if (head == null) {
// 			head = buckets[bucketIdx++].head;
// 		}
// 		var v = head.value;
// 		head = head.next;
// 		return v;
// 	}
// }
