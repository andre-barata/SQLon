-- SQLon: the marker database of the two-server stale-list walk (G7).
--
-- One marker per server, named by the tier's substitution (SQLOMARK), so the
-- walk can tell the two servers' answers apart: after the Connect form is
-- re-addressed to the second server and its Database arrow pressed, the list
-- that comes back must hold the second server's marker and not the first
-- server's. The IF DB_ID guard keeps a re-run from failing on a server that
-- already holds the marker - the marker is a name, not a fixture.
IF DB_ID('SQLOMARK') IS NULL CREATE DATABASE SQLOMARK
GO