import type { NextConfig } from "next";

// Address of the Ansekai backend, the browser only talks to this server
const backendUrl = process.env.ANSEKAI_BACKEND_URL ?? "http://127.0.0.1:4000";

const nextConfig: NextConfig = {
  // A release takes the standalone build, the server and only the packages it runs with
  output: "standalone",
  cacheComponents: true,
  partialPrefetching: true,
  // Models and the pictures of the landing change rarely, a visitor who comes back doesn't fetch them again for a week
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
      ...["/models/:path*", "/landing/:path*"].map((source) => ({
        source,
        headers: [{ key: "Cache-Control", value: "public, max-age=604800, stale-while-revalidate=86400" }],
      })),
    ];
  },
  async rewrites() {
    return {
      // OAuth and the MCP server of AI assistants live on the backend too, before any page so the hidden admin path never takes them
      // Caddy sends them there in production
      beforeFiles: [
        { source: "/oauth/:path*", destination: `${backendUrl}/oauth/:path*` },
        { source: "/mcp", destination: `${backendUrl}/mcp` },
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
