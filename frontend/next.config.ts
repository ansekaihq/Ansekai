import type { NextConfig } from "next";

// Address of the Tsunagi backend, the browser only talks to this server
const backendUrl = process.env.ANSEKAI_BACKEND_URL ?? "http://127.0.0.1:4000";

const nextConfig: NextConfig = {
  cacheComponents: true,
  partialPrefetching: true,
  async rewrites() {
    return [
      {
        source: "/api/:path*",
        destination: `${backendUrl}/api/:path*`,
      },
    ];
  },
};

export default nextConfig;
