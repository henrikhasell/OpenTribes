// The join handshake for servers that use TribesNext accounts.
//
// When a client joins, the server asks for the account certificate and then
// tests the client: it encrypts a challenge under the account's public key, and
// only a client holding the private key can return it. The client also checks
// the server's reply, so that a replayed challenge is caught.
//
// Command names are fixed by the server's side of the protocol.

$TribesNext::Encrypted = "";
$TribesNext::ClientChallenge = "";

// Addresses are "IP:a.b.c.d:port" from the connection. Only the IP is used.
// $TribesNext::TestServerAddress stands in for ServerConnection in local tests.
function TribesNext::serverAddress()
{
	if (isObject(ServerConnection))
		return ServerConnection.getAddress();
	return $TribesNext::TestServerAddress;
}

function TribesNext::hexByte(%value)
{
	%digits = "0123456789abcdef";
	return getSubStr(%digits, mFloor(%value / 16), 1) @ getSubStr(%digits, %value % 16, 1);
}

// "a.b.c.d" to eight hex digits
function TribesNext::ipToHex(%ip)
{
	%hex = "";
	for (%i = 0; %i < 4; %i++)
		%hex = %hex @ TribesNext::hexByte(getWord(strreplace(%ip, ".", " "), %i));
	return %hex;
}

function TribesNext::hexPair(%pair)
{
	%digits = "0123456789abcdef";
	return strstr(%digits, getSubStr(%pair, 0, 1)) * 16 + strstr(%digits, getSubStr(%pair, 1, 1));
}

// eight hex digits to "a.b.c.d"
function TribesNext::hexBlockToIP(%hex)
{
	%ip = "";
	for (%i = 0; %i < 4; %i++)
		%ip = %ip @ "." @ TribesNext::hexPair(getSubStr(%hex, %i * 2, 2));
	return getSubStr(%ip, 1, strlen(%ip) - 1);
}

function TribesNext::serverHexAddress()
{
	%address = TribesNext::serverAddress();
	%ip = getSubStr(%address, strstr(%address, ":") + 1, strlen(%address));
	%ip = getSubStr(%ip, 0, strstr(%ip, ":"));
	return TribesNext::ipToHex(%ip);
}

// Whether a connection from source may claim destination as its address: the
// machine's internet address, or an address on the same private network.
function TribesNext::reasonableConnection(%source, %destination)
{
	if ($TribesNext::PublicIP !$= "" && %destination $= $TribesNext::PublicIP)
		return true;
	if ($Host::BindAddress !$= "" && %destination $= $Host::BindAddress)
		return true;

	%dA = getWord(strreplace(%destination, ".", " "), 0);
	%dB = getWord(strreplace(%destination, ".", " "), 1);
	%sA = getWord(strreplace(%source, ".", " "), 0);
	%sB = getWord(strreplace(%source, ".", " "), 1);

	if (%dA == 10)
		return %sA == 10;
	if (%dA == 172 && %dB >= 16 && %dB <= 31)
		return %sA == 172 && %sB >= 16 && %sB <= 31;
	if (%dA == 192 && %dB == 168)
		return %sA == 192 && %sB == 168;
	if (%dA == 169 && %dB == 254)
		return %sA == 169 && %sB == 254;
	return false;
}

function TribesNext::reject(%message)
{
	error("TribesNext: " @ %message @ ".");
	disconnect();
}

// The server wants our certificate, sent in 200-character pieces, and a
// challenge: a random number, then the server's address as we see it.
function clientCmdt2csri_pokeClient(%version)
{
	if ($TribesNext::Cert $= "")
	{
		error("TribesNext: this server needs a TribesNext account. Log in with TribesNext::login first.");
		return;
	}

	$TribesNext::Encrypted = "";
	%cert = $TribesNext::Cert;
	for (%i = 0; %i < strlen(%cert); %i += 200)
		commandToServer('t2csri_sendCertChunk', getSubStr(%cert, %i, 200));

	$TribesNext::ClientChallenge = tnRandomHex(8) @ TribesNext::serverHexAddress();
	commandToServer('t2csri_sendChallenge', $TribesNext::ClientChallenge);
}

function clientCmdt2csri_getChallengeChunk(%chunk)
{
	$TribesNext::Encrypted = $TribesNext::Encrypted @ %chunk;
}

// The server's encrypted reply: decrypt it with our private key, check that it
// starts with our challenge, then answer with the rest.
function clientCmdt2csri_decryptChallenge()
{
	if ($TribesNext::D $= "")
	{
		TribesNext::reject("not logged in");
		return;
	}

	%plain = tnModExpHex($TribesNext::Encrypted, $TribesNext::D, $TribesNext::N);
	if (%plain $= "")
	{
		TribesNext::reject("the server's challenge was not valid");
		return;
	}

	%replayed = getSubStr(%plain, 0, strlen($TribesNext::ClientChallenge));
	if (%replayed !$= $TribesNext::ClientChallenge)
	{
		TribesNext::reject("the server sent back the wrong client challenge");
		return;
	}

	%serverChallenge = getSubStr(%plain, strlen(%replayed), strlen(%plain));
	if (strlen(%serverChallenge) < 8)
	{
		TribesNext::reject("the server's challenge was too short");
		return;
	}

	// the last eight digits are the address the server sees us connecting from
	%seenByServer = TribesNext::hexBlockToIP(getSubStr(%serverChallenge, strlen(%serverChallenge) - 8, 8));
	if (!TribesNext::reasonableConnection(TribesNext::hexBlockToIP(TribesNext::serverHexAddress()), %seenByServer))
	{
		TribesNext::reject("the server's challenge names an unreasonable address");
		return;
	}

	schedule(getRandom(128, 512), 0, commandToServer, 't2csri_challengeResponse', %serverChallenge);
}
