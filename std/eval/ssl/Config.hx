package eval.ssl;

import sys.ssl.Certificate;
import sys.ssl.Key;

enum abstract VerifyMode(Int) {
	var Required = 0;
	var Optional = 1;
	var None = 2;
}

extern class Config {
	function new(is_server:Bool);
	function setVerifyMode(mode:VerifyMode):Void;
	function setCertAndKey(cert:Certificate, key:sys.ssl.Key):Void;
	function setSniCallback(cb:(name:String) -> {cert: Certificate, key: Key}):Void;
	function setCa(ca:Null<Certificate>):Void;
}