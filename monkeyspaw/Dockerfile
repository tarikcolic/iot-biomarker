# ASP.NET Core API image. Used by Vercel (vercel.json → services.api) and works
# unchanged on Render, Railway, Fly.io or Azure Container Apps.

FROM mcr.microsoft.com/dotnet/sdk:10.0 AS build
WORKDIR /src
COPY monkeyspaw.csproj ./
RUN dotnet restore
COPY . .
RUN dotnet publish monkeyspaw.csproj -c Release -o /app /p:UseAppHost=false

# Chiseled = no shell, no package manager, non-root: small and locked down.
FROM mcr.microsoft.com/dotnet/aspnet:10.0-noble-chiseled
WORKDIR /app
COPY --from=build /app .
# Vercel routes traffic to port 80 by default; Program.cs binds 0.0.0.0:$PORT.
ENV PORT=80 \
    DOTNET_EnableDiagnostics=0
ENTRYPOINT ["dotnet", "monkeyspaw.dll"]
