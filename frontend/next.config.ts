import type { NextConfig } from "next";

// Address of the Ansekai backend, the browser only talks to this server
const backendUrl = process.env.ANSEKAI_BACKEND_URL ?? "http://127.0.0.1:4000";

const nextConfig: NextConfig = {
  cacheComponents: true,
  partialPrefetching: true,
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
