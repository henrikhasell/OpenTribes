// Console commands for TribesNext accounts.

function TribesNext::status()
{
	echo("TribesNext account: " @ ($TribesNext::Account $= "" ? "(not logged in)" : $TribesNext::Account));
	echo("TribesNext account server: " @ ($TribesNext::AuthAddress $= "" ? "(not looked up)" : $TribesNext::AuthAddress));
	echo("TribesNext internet address: " @ ($TribesNext::PublicIP $= "" ? "(unknown)" : $TribesNext::PublicIP));
}
