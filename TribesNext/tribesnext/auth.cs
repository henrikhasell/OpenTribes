// TribesNext account server access for OpenTribes.
//
// The account server is reached over plain TCP. Its address comes from an
// HTTP lookup on the TribesNext site, signed with the server's RSA key, so the
// address is checked before anything is sent to it. Requests are one at a
// time, and each ends when the server closes the connection.

// The account server's public key: a 4096-bit modulus with exponent 3, the
// key the TribesNext client checks lookups against.
$TribesNext::AuthModulus = "a2303d7c7d3ff28daa2dfd4f7fddcbb939aa461a3a298f22f4cbc8f87c6e584479861b1a638ea2daf87a18420f65b486cbe70453ce4f5f38a55b30026457eab3ef2716aa409d25cb8b809a9ef06e3bcdc5b37f0d975cca972601d6a6d4be10e8e5994708e878ab846caa58466eea79ccd1b49f9f06e4d6b335ba2b47b6dc81a04167a2c2fa2b9f847c1375cb6fef1a3c7ced04f750a9605fab584d2d2a4bbed6d41d4c2eeb5e223ac3bc6d8ac025f4b25bb1058998f768025baea18272a3bddab58f94a9cb4a14452eaf7a50812e012fc42feb5d986183da134f168b447e4da6e00c351bc679b098b78bfdf3e17efcd65ec3d2098a14426957db5e30fa01292961f3caf3aadb12aff45782dd9f8737953491c90ad4df8b76ef2559b4ef3bae957f964cf4c9ded3d2171c9d190ba5a6a079a3d75f2c583217db626bd4074a2559794b475a9c2384096aa2b4816d2e61c144d1de14164b77428a5329da3a4a8174b6a84d8733495ac6bc7efa981f23b4f401a6216e18771856721c74ff136c1cbe7449de0dff26c04f940d3ce31ef369e3b09932ffe7ffb347554bd2171dc5c79337a6d0dad0f8aa5f45bf054d0d0e5b73eaa83e6fdcaf4cbf2422697aa570823c682d76087b6815b0212c80e3ed550420a45f70533214619efc468548af45b6e73fec0acbae55b08c978c0c3de09c79a50626502c49b541b7bf002508cc5a8095";
$TribesNext::AuthExponent = "3";

$TribesNext::Host = "www.tribesnext.com";
$TribesNext::RequestTimeout = 30000;
$TribesNext::RequestNumber = 0;
$TribesNext::Link = "";

// the account server's "host:port", once a lookup has been verified
$TribesNext::AuthAddress = "";
// this machine's internet address, from the site, for the connection check
$TribesNext::PublicIP = "";

// Starts a request. purpose names the handler that gets the reply; http says
// whether the reply starts with HTTP headers. One request runs at a time. Each
// request gets its own connection object, tagged with its number, so that a
// late callback from an earlier one is ignored.
function TribesNext::request(%purpose, %address, %data, %http)
{
	if ($TribesNext::Busy)
		return false;

	if (isObject($TribesNext::Link))
		$TribesNext::Link.delete();

	$TribesNext::Busy = 1;
	$TribesNext::Purpose = %purpose;
	$TribesNext::RequestNumber++;

	%link = new TCPObject() { class = "TribesNextLink"; };
	%link.tnRequest = $TribesNext::RequestNumber;
	%link.data = %data;
	%link.reply = "";
	%link.inBody = !%http;
	%link.http = %http;
	$TribesNext::Link = %link;

	%link.connect(%address);
	$TribesNext::TimeoutEvent = schedule($TribesNext::RequestTimeout, 0, "TribesNext::requestTimedOut");
	return true;
}

function TribesNext::requestTimedOut()
{
	$TribesNext::TimeoutEvent = "";
	if (!$TribesNext::Busy)
		return;

	// clear the request first, so a disconnect that follows is ignored
	$TribesNext::Busy = 0;
	if (isObject($TribesNext::Link))
		$TribesNext::Link.disconnect();
	$TribesNext::Reply = "";
	$TribesNext::Error = "timed out";
	schedule(1, 0, "TribesNext::dispatch");
}

// Ends the request once: stores its reply and runs its handler after the
// connection's callback has returned.
function TribesNext::finish(%link, %error)
{
	if (!$TribesNext::Busy || !isObject(%link) || %link.tnRequest != $TribesNext::RequestNumber)
		return;

	if ($TribesNext::TimeoutEvent !$= "")
	{
		cancel($TribesNext::TimeoutEvent);
		$TribesNext::TimeoutEvent = "";
	}

	$TribesNext::Busy = 0;
	$TribesNext::Reply = %link.reply;
	$TribesNext::Error = %error;
	%link.disconnect();
	schedule(1, 0, "TribesNext::dispatch");
}

function TribesNext::dispatch()
{
	%reply = $TribesNext::Reply;
	%error = $TribesNext::Error;
	$TribesNext::Reply = "";
	$TribesNext::Error = "";

	if ($TribesNext::Purpose $= "lookup")
		TribesNext::onLookupReply(%reply, %error);
	else if ($TribesNext::Purpose $= "ip")
		TribesNext::onIPReply(%reply, %error);
	else if ($TribesNext::Purpose $= "recover")
		TribesNext::onRecoverReply(%reply, %error);
}

function TribesNextLink::onConnected(%this)
{
	%this.send(%this.data);
}

function TribesNextLink::onConnectFailed(%this)
{
	TribesNext::finish(%this, "could not connect");
}

function TribesNextLink::onDNSFailed(%this)
{
	TribesNext::finish(%this, "could not find the server");
}

function TribesNextLink::onDisconnect(%this)
{
	TribesNext::finish(%this, "");
}

function TribesNextLink::onLine(%this, %line)
{
	%line = strReplace(%line, "\r", "");
	if (!%this.inBody)
	{
		// HTTP headers end at the first empty line
		if (trim(%line) $= "")
			%this.inBody = 1;
		return;
	}
	%this.reply = %this.reply @ %line @ "\n";

	// The account server keeps the connection open after its reply, so a reply
	// is complete once the line stream has been quiet for a moment.
	if (!%this.http)
	{
		if (%this.quietEvent !$= "")
			cancel(%this.quietEvent);
		%this.quietEvent = schedule(700, 0, "TribesNext::replyQuiet", %this);
	}
}

function TribesNext::replyQuiet(%link)
{
	if (!isObject(%link))
		return;
	%link.quietEvent = "";
	TribesNext::finish(%link, "");
}

// GET a path from the TribesNext site, on port 80.
function TribesNext::httpGet(%purpose, %path)
{
	%data = "GET " @ %path @ " HTTP/1.1\r\nHost: " @ $TribesNext::Host @ "\r\nUser-Agent: OpenTribes\r\nConnection: close\r\n\r\n";
	return TribesNext::request(%purpose, $TribesNext::Host @ ":80", %data, true);
}

// Fetch the account server's address and check its signature; the reply goes
// to TribesNext::onLookupReply.
function TribesNext::lookupAuthServer()
{
	if (!TribesNext::httpGet("lookup", "/auth"))
		echo("TribesNext: busy, try again.");
}

function TribesNext::onLookupReply(%reply, %error)
{
	if (%error !$= "")
	{
		error("TribesNext: account server lookup failed (" @ %error @ ").");
		return;
	}

	// the reply is "host:port<TAB>signature" on its first line
	%address = getField(%reply, 0);
	%signature = getField(%reply, 1);
	if (%address $= "" || %signature $= "")
	{
		error("TribesNext: account server lookup gave an unexpected reply.");
		return;
	}

	// the signature is the server's RSA signature over the address's SHA-1
	%recovered = tnModExpHex(%signature, $TribesNext::AuthExponent, $TribesNext::AuthModulus);
	while (strlen(%recovered) < 40 && %recovered !$= "")
		%recovered = "0" @ %recovered;
	if (%recovered $= "" || %recovered !$= tnSha1(%address))
	{
		error("TribesNext: account server lookup has a bad signature. Not connecting.");
		return;
	}

	$TribesNext::AuthAddress = %address;
	echo("TribesNext: account server is " @ %address @ ".");
	TribesNext::lookupPublicIP();
}

// Ask the site for this machine's internet address.
function TribesNext::lookupPublicIP()
{
	if (!TribesNext::httpGet("ip", "/whatismyip.php"))
		echo("TribesNext: busy, try again.");
}

function TribesNext::onIPReply(%reply, %error)
{
	if (%error !$= "")
	{
		warn("TribesNext: could not find this machine's internet address (" @ %error @ ").");
		return;
	}

	%ip = trim(%reply);
	if (getWordCount(strreplace(%ip, ".", " ")) != 4)
	{
		warn("TribesNext: internet address reply was not an IP address.");
		return;
	}
	$TribesNext::PublicIP = %ip;
	echo("TribesNext: internet address is " @ %ip @ ".");
}

// Look up the account server (if needed) and this machine's address.
function TribesNext::prepare()
{
	if ($TribesNext::AuthAddress $= "")
		TribesNext::lookupAuthServer();
	else if ($TribesNext::PublicIP $= "")
		TribesNext::lookupPublicIP();
}
