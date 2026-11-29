// TribesNext accounts on this machine: the certificate store, the encrypted
// account keys, logging in, and downloading an account from the account server.
//
// Stores are plain text, one account per line, tab-separated:
//   public store:   name<TAB>guid<TAB>e<TAB>n<TAB>signature
//   private store:  name<TAB>nonce:encrypted-key
// The private key is stored RC4-encrypted under a key made from the password
// and the nonce, and the nonce is the SHA-1 of the key, so a wrong password is
// caught by the check after decryption.

$TribesNext::PublicStore = "prefs/tribesnext-public.store";
$TribesNext::PrivateStore = "prefs/tribesnext-private.store";

// the logged-in account, once TribesNext::login succeeds
$TribesNext::Account = "";
$TribesNext::Cert = "";   // name, guid, e, n, signature: sent to game servers
$TribesNext::N = "";
$TribesNext::D = "";      // the private exponent: never sent

// The last line in a store file for the given account name, without the line
// ending. Later lines win, so a re-downloaded account replaces the old one.
function TribesNext::findStoreLine(%path, %name)
{
	%found = "";
	%file = new FileObject();
	if (%file.openForRead(%path))
	{
		while (!%file.isEOF())
		{
			%line = strreplace(%file.readLine(), "\r", "");
			if (strlwr(getField(%line, 0)) $= strlwr(%name) && %line !$= "")
				%found = %line;
		}
		%file.close();
	}
	%file.delete();
	return %found;
}

function TribesNext::appendStoreLine(%path, %line)
{
	%file = new FileObject();
	%ok = %file.openForAppend(%path);
	if (%ok)
	{
		%file.writeLine(%line);
		%file.close();
	}
	%file.delete();
	return %ok;
}

// The private key from a store entry, checked against its nonce. Returns ""
// when the password is wrong.
function TribesNext::decryptKey(%block, %password, %nonce)
{
	%key = tnRc4Hex(tnSha1(%password @ %nonce), %block);
	if (%key $= "")
		return "";
	if (tnSha1(%key) $= %nonce)
		return %key;

	// Keys saved with an odd number of digits can come back with a damaged
	// last byte. Try to repair the last one or two digits against the nonce.
	%digits = "0123456789abcdef";
	%trimmed = getSubStr(%key, 0, strlen(%key) - 2);
	for (%i = 0; %i < 16; %i++)
	{
		%candidate = %trimmed @ getSubStr(%digits, %i, 1);
		if (tnSha1(%candidate) $= %nonce)
			return %candidate;
	}
	for (%i = 0; %i < 16; %i++)
	{
		for (%j = 0; %j < 16; %j++)
		{
			%candidate = %trimmed @ getSubStr(%digits, %i, 1) @ getSubStr(%digits, %j, 1);
			if (tnSha1(%candidate) $= %nonce)
				return %candidate;
		}
	}
	return "";
}

// Log in to a stored account. Returns SUCCESS, NO_SUCH_ACCOUNT, BAD_STORE or
// INVALID_PASSWORD.
function TribesNext::login(%name, %password)
{
	%cert = TribesNext::findStoreLine($TribesNext::PublicStore, %name);
	%keyLine = TribesNext::findStoreLine($TribesNext::PrivateStore, %name);
	if (%cert $= "" || %keyLine $= "")
		return "NO_SUCH_ACCOUNT";

	%encrypted = getField(%keyLine, 1);
	%colon = strstr(%encrypted, ":");
	if (%colon < 0)
		return "BAD_STORE";
	%nonce = getSubStr(%encrypted, 0, %colon);
	%block = getSubStr(%encrypted, %colon + 1, strlen(%encrypted));

	%key = TribesNext::decryptKey(%block, %password, %nonce);
	if (%key $= "")
		return "INVALID_PASSWORD";

	$TribesNext::Account = getField(%cert, 0);
	$TribesNext::Cert = %cert;
	$TribesNext::E = getField(%cert, 2);
	$TribesNext::N = getField(%cert, 3);
	$TribesNext::D = %key;
	return "SUCCESS";
}

function TribesNext::logout()
{
	$TribesNext::Account = "";
	$TribesNext::Cert = "";
	$TribesNext::E = "";
	$TribesNext::N = "";
	$TribesNext::D = "";
}

// The value after a prefix on the first reply line that starts with it.
function TribesNext::replyValue(%reply, %prefix)
{
	while (%reply !$= "")
	{
		%end = strstr(%reply, "\n");
		if (%end < 0)
		{
			%line = %reply;
			%reply = "";
		}
		else
		{
			%line = getSubStr(%reply, 0, %end);
			%reply = getSubStr(%reply, %end + 1, strlen(%reply));
		}
		if (strstr(%line, %prefix) == 0)
			return trim(getSubStr(%line, strlen(%prefix), strlen(%line)));
	}
	return "";
}

// Download an account from the account server into the stores, then log in
// with it. The server checks a hash of the password, so the password itself
// never leaves the machine.
function TribesNext::recover(%name, %password)
{
	if ($TribesNext::AuthAddress $= "")
	{
		echo("TribesNext: the account server has not been looked up yet. Run TribesNext::prepare() first.");
		return false;
	}

	%authStored = tnSha1("3.14159265" @ strlwr(%name) @ %password);
	%utc = tnUtcTimestamp();
	%timeNonce = tnSha1(%utc @ strlwr(%name));
	%requestHash = tnSha1(%authStored @ %timeNonce);

	$TribesNext::RecoverName = %name;
	$TribesNext::RecoverPassword = %password;
	if (!TribesNext::request("recover", $TribesNext::AuthAddress, "RECOVER\t" @ %name @ "\t" @ %utc @ "\t" @ %requestHash @ "\n", false))
	{
		echo("TribesNext: busy, try again.");
		return false;
	}
	return true;
}

function TribesNext::onRecoverReply(%reply, %error)
{
	%name = $TribesNext::RecoverName;
	%password = $TribesNext::RecoverPassword;
	$TribesNext::RecoverPassword = "";

	%cert = TribesNext::replyValue(%reply, "CERT:");
	%exp = TribesNext::replyValue(%reply, "EXP:");
	if (%error !$= "" || %cert $= "" || %exp $= "")
	{
		%answer = trim(%reply);
		if (%answer $= "NOTFOUND")
			error("TribesNext: no account with that name.");
		else if (%answer $= "INVALIDPASSWORD")
			error("TribesNext: wrong password for that account.");
		else
			error("TribesNext: could not download the account" @ (%error !$= "" ? " (" @ %error @ ")" : "") @ ".");
		return;
	}

	TribesNext::appendStoreLine($TribesNext::PublicStore, %cert);
	TribesNext::appendStoreLine($TribesNext::PrivateStore, getField(%cert, 0) @ "\t" @ %exp);
	echo("TribesNext: account " @ getField(%cert, 0) @ " downloaded.");

	%status = TribesNext::login(%name, %password);
	echo("TribesNext: login " @ %status @ ".");
}
