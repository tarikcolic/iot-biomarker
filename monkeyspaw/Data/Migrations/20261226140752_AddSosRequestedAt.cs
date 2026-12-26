using System;
using Microsoft.EntityFrameworkCore.Migrations;

#nullable disable

namespace MonkeysPaw.Data.Migrations
{
    /// <inheritdoc />
    public partial class AddSosRequestedAt : Migration
    {
        /// <inheritdoc />
        protected override void Up(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.AddColumn<DateTime>(
                name: "SosRequestedAt",
                table: "Devices",
                type: "timestamp with time zone",
                nullable: true);
        }

        /// <inheritdoc />
        protected override void Down(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.DropColumn(
                name: "SosRequestedAt",
                table: "Devices");
        }
    }
}
