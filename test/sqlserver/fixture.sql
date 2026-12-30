-- SQLon: the fixture the live-server tests assert against.
--
-- The same object names, the same columns and the same rows on every server, so one
-- assertion set runs against SQL Server 2000 and 2025 and a difference means the
-- server or the protocol differs - not the fixture.
-- Core table (2000 upward). Types the 2000 server has never heard of are in
-- sqlo_modern, which only the 2005-up servers get: a type rejected there is the
-- server being honest, not a bug to chase.

IF OBJECT_ID('dbo.sqlo_core') IS NOT NULL DROP TABLE dbo.sqlo_core
GO
CREATE TABLE dbo.sqlo_core (
    id           int          NOT NULL,
    c_tinyint    tinyint          NULL,
    c_smallint   smallint         NULL,
    c_int        int              NULL,
    c_bit        bit              NULL,
    c_decimal    decimal(18,4)    NULL,
    c_numeric    numeric(10,2)    NULL,
    c_money      money            NULL,
    c_smallmoney smallmoney       NULL,
    c_float      float            NULL,
    c_real       real             NULL,
    c_char       char(10)         NULL,
    c_varchar    varchar(50)      NULL,
    c_nchar      nchar(10)        NULL,
    c_nvarchar   nvarchar(50)     NULL,
    c_binary     binary(8)        NULL,
    c_varbinary  varbinary(50)    NULL,
    c_datetime   datetime         NULL,
    c_smalldatetime smalldatetime NULL,
    c_uniqueid   uniqueidentifier NULL,
    c_text       text             NULL,
    CONSTRAINT pk_sqlo_core PRIMARY KEY (id)
)
GO

-- three rows: the ordinary one, the edge-value one, and the NULL one. The NULL row
-- is the one that finds a grid that prints a default instead of nothing.
INSERT INTO dbo.sqlo_core VALUES (
    1, 255, -32768, 2147483647, 1, 1234567890.1234, -99999999.99,
    -922337.2036, 214767.3647, 1.7976931348623157E308, -3.402823E38,
    'ab', 'plain ascii', N'fixed width', N'unicode text',
    0x0102030405060708, 0xDEADBEEF,
    '1753-01-01T00:00:00', '1900-01-01T00:00:00',
    '00000000-0000-0000-0000-000000000000', 'first text value')
GO
INSERT INTO dbo.sqlo_core VALUES (
    2, 0, 32767, -2147483648, 0, 0.0001, 0.01,
    0.00, -214768.3648, 2.2250738585072014E-308, 1.175494E-38,
    '', '', N'', N'',
    0x0000000000000000, 0x00,
    '2000-02-29T12:30:45', '2079-06-06T23:59:00',
    '12345678-1234-1234-1234-1234567890AB', '')
GO
INSERT INTO dbo.sqlo_core VALUES (
    3, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL)
GO

-- The modern table lives in fixture-modern.sql. It is not in this file because SQL
-- Server parses a whole batch before it runs any of it: a `varchar(max)` column inside
-- an `IF` that a 2000 server never takes still fails at parse time with
-- "Incorrect syntax near 'max'". Guarding it with a version test therefore does not
-- work, and hiding it in a string to be executed later is a trick that buys noise.
-- The loader loads this file everywhere and that file only where the server has the
-- types; which servers those are is a fact about the server, not a branch in a script.
-- The answers a batch of statements has to sort out: two result sets, a notice that
-- is not an error, an error that is not the end, and a return value.
IF OBJECT_ID('dbo.sqlo_two_results') IS NOT NULL DROP PROCEDURE dbo.sqlo_two_results
GO
CREATE PROCEDURE dbo.sqlo_two_results AS
BEGIN
    SET NOCOUNT ON
    SELECT id, c_int AS answer FROM dbo.sqlo_core WHERE id = 1
    SELECT 'second' AS which, COUNT(*) AS howmany FROM dbo.sqlo_core
    RAISERROR('a notice from the server', 10, 1) WITH NOWAIT
    RETURN 7
END
GO

IF OBJECT_ID('dbo.sqlo_raises') IS NOT NULL DROP PROCEDURE dbo.sqlo_raises
GO
CREATE PROCEDURE dbo.sqlo_raises AS
BEGIN
    SELECT 1 AS before_error
    RAISERROR('a deliberate error for the test', 16, 1)
    SELECT 2 AS after_error
END
GO

IF OBJECT_ID('dbo.sqlo_echo') IS NOT NULL DROP PROCEDURE dbo.sqlo_echo
GO
CREATE PROCEDURE dbo.sqlo_echo @n int, @s varchar(50) AS
BEGIN
    SET NOCOUNT ON
    SELECT @n AS gave_int, @s AS gave_string
END
GO

-- For the cancel-a-running-query test: five seconds is long enough to press Esc
-- and short enough not to slow the suite down.
IF OBJECT_ID('dbo.sqlo_slow') IS NOT NULL DROP PROCEDURE dbo.sqlo_slow
GO
CREATE PROCEDURE dbo.sqlo_slow AS
BEGIN
    SELECT 'start' AS phase
    WAITFOR DELAY '00:00:05'
    SELECT 'end' AS phase
END
GO
