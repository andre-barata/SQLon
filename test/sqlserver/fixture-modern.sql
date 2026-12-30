-- SQLon: the part of the fixture only 2005-up servers can parse.
-- Loaded separately from fixture.sql on purpose - see the note there. Loading this on
-- a 2000 server fails with a syntax error, and that is the server being correct.

IF OBJECT_ID('dbo.sqlo_modern') IS NOT NULL DROP TABLE dbo.sqlo_modern
GO
CREATE TABLE dbo.sqlo_modern (
    id           int              NOT NULL,
    c_bigint     bigint           NULL,
    c_date       date             NULL,
    c_time       time(7)          NULL,
    c_datetime2  datetime2(7)     NULL,
    c_dtoffset   datetimeoffset(7) NULL,
    c_vmax       varchar(max)     NULL,
    c_nmax       nvarchar(max)    NULL,
    c_xml        xml              NULL,
    c_variant    sql_variant      NULL,
    CONSTRAINT pk_sqlo_modern PRIMARY KEY (id)
)
GO

INSERT INTO dbo.sqlo_modern VALUES (
    1, 9223372036854775807, '0001-01-01', '23:59:59.9999999',
    '9999-12-31 23:59:59.9999999', '2025-11-30 10:20:30.1234567+02:00',
    'a value long enough to have been impossible before 2005', N'unicode large value',
    '<root><item id="1">one</item></root>', 12345)
GO
INSERT INTO dbo.sqlo_modern VALUES (
    2, -9223372036854775808, '9999-12-31', '00:00:00.0000000',
    '0001-01-01 00:00:00.0000000', '1900-01-01 00:00:00.0000000-14:00',
    '', N'', '<a/>', 'a string as a variant')
GO
INSERT INTO dbo.sqlo_modern VALUES (3, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL)
GO
