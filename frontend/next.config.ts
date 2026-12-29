import type { NextConfig } from "next";

// Address of the Ansekai backend, the browser only talks to this server
const backendUrl = process.env.ANSEKAI_BACKEND_URL ?? "http://127.0.0.1:4000";

const nextConfig: NextConfig = {
  // A release takes the standalone build, the server and only the packages it runs with
  output: "standalone",
  cacheComponents: true,
  partialPrefetching: true,
  poweredByHeader: false,
  async headers() {
    return [
      // No other site may put a page in a frame: a hidden frame of the consent page or the admin side could take a click meant for something else
      {
        source: "/:path*",
        headers: [
          { key: "X-Frame-Options", value: "DENY" },
          { key: "Content-Security-Policy", value: "frame-ancestors 'none'; base-uri 'self'; object-src 'none'" },
        ],
      },
      // Models, the characters, the logo and the pictures of the landing and its pages change rarely, a visitor who comes back doesn't fetch them again for a week
      // They are files of the public folder without a word of any account in them, so a cache in front may keep them as well
      // Only names with a dot: /models/users has no file, the admin side would answer it and no cache may keep that
      ...["/(models|landing|worlds|jams|characters)/(.*\\.[a-z0-9]+)", "/logo.svg"].map((source) => ({
        source,
        headers: [{ key: "Cache-Control", value: "public, max-age=604800, stale-while-revalidate=86400" }],
      })),
      // The pages of lib/pages are the same for everybody, a cache in front may keep them for a minute. A browser always asks and gets a 304 while
      // nothing changed. The router of Next asks the same address with the header RSC and gets data or a redirect: a cache that kept those would
      // hand them to everybody instead of the page, and Next itself allows a year for them. The proxy can't tell the two apart, it never sees that header
      { source: "/(engines|compare|guides)/(.*)", headers: [{ key: "Cache-Control", value: "private, no-cache, no-store, max-age=0, must-revalidate" }] },
      {
        source: "/(engines|compare|guides)/([a-z0-9-]+)",
        missing: [{ type: "header", key: "rsc" }],
        headers: [{ key: "Cache-Control", value: "public, max-age=0, s-maxage=60" }],
      },
    ];
  },
  async rewrites() {
    return {
      // OAuth and the MCP servers of AI assistants live on the backend too, before any page so the hidden admin path never takes them
      // Caddy sends them there in production
      beforeFiles: [
        { source: "/oauth/:path*", destination: `${backendUrl}/oauth/:path*` },
        { source: "/mcp", destination: `${backendUrl}/mcp` },
        { source: "/mcp/docs", destination: `${backendUrl}/mcp/docs` },
        { source: "/.well-known/oauth-authorization-server", destination: `${backendUrl}/.well-known/oauth-authorization-server` },
        { source: "/.well-known/oauth-protected-resource/:path*", destination: `${backendUrl}/.well-known/oauth-protected-resource/:path*` },
      ],
      afterFiles: [
        {
          source: "/api/:path*",
          destination: `${backendUrl}/api/:path*`,
        },
      ],
      fallback: [],
    };
  },
};

export default nextConfig;
