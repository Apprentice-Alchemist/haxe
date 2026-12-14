package ssl;

import sys.ssl.*;
import utest.Assert;

class TestSocket extends utest.Test {
	function testImmediateClose() {
		try {
			final socket = new Socket();
			socket.close();
			Assert.pass();
		} catch (e) {
			Assert.fail('Closing unused socket failed: ${e}');
		}
	}

// Lua implementation is incomplete
#if !lua
	function testRoundtrip() {
		var cert = Certificate.loadFile("data/ssl/cert.pem");
		var key = Key.loadFile("data/ssl/key.pem", false);

		var sock = new Socket();

		sock.verifyCert = false;

		sock.setCertificate(cert, key);

		sock.bind(new sys.net.Host("127.0.0.1"), 0);
		sock.listen(1);

		var h = sock.host();

		var proc = UtilityProcess.spawnUtility(["sslClient", "localhost", Std.string(h.port)]);

		try {
			var client = sock.accept();
			var b = client.input.readAll();
			Assert.equals("Hello World!", b.toString());
			client.close();
			sock.close();
		} catch(e) {
			proc.exitCode();
			Sys.print(proc.stdout.readAll().toString());
			Sys.print(proc.stderr.readAll().toString());
			throw e;
		}
		utest.Assert.equals(0, proc.exitCode());
		Sys.print(proc.stdout.readAll().toString());
		Sys.print(proc.stderr.readAll().toString());
	}

	function testSNI() {
		var cert = Certificate.loadFile("data/ssl/cert-foobar.pem");
		var key = Key.loadFile("data/ssl/key-foobar.pem", false);

		var sock = new Socket();

		sock.verifyCert = false;

		sock.addSNICertificate(s -> s == "foobar", cert, key);

		sock.bind(new sys.net.Host("127.0.0.1"), 0);
		sock.listen(1);

		var h = sock.host();

		var proc = UtilityProcess.spawnUtility(["sslClient", "foobar", Std.string(h.port)]);

		try {
			var client = sock.accept();
			var b = client.input.readAll();
			Assert.equals("Hello World!", b.toString());
			client.close();
			sock.close();
		} catch (e) {
			proc.exitCode();
			Sys.print(proc.stdout.readAll().toString());
			Sys.print(proc.stderr.readAll().toString());
			throw e;
		}
		utest.Assert.equals(0, proc.exitCode());
		Sys.print(proc.stdout.readAll().toString());
		Sys.print(proc.stderr.readAll().toString());
	}
#end
}
