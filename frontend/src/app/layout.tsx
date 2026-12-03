import type { Metadata, Viewport } from "next";
import { DM_Sans } from "next/font/google";
import localFont from "next/font/local";
import { Suspense } from "react";

import { CookieNotice } from "@/components/legal/cookie-notice";
import { IrisTransition } from "@/components/motion/iris-transition";
import { SmoothScroll } from "@/components/motion/smooth-scroll";

import "./globals.css";

// Fredoka has no ş, ğ or İ, these files add them from its own cedilla, breve and dot (fonts/build.py)
const display = localFont({
  variable: "--font-display",
  src: [
    { path: "./fonts/fredoka-300.woff2", weight: "300" },
    { path: "./fonts/fredoka-400.woff2", weight: "400" },
    { path: "./fonts/fredoka-500.woff2", weight: "500" },
    { path: "./fonts/fredoka-600.woff2", weight: "600" },
    { path: "./fonts/fredoka-700.woff2", weight: "700" },
  ],
});

const body = DM_Sans({
  variable: "--font-body",
  subsets: ["latin", "latin-ext"],
});

export const metadata: Metadata = {
  title: "Ansekai",
  description: "Backend infrastructure and a web panel for multiplayer games",
  applicationName: "Ansekai",
};

// The color of the browser bar on phones, Discord also paints the edge of a shared link with it
export const viewport: Viewport = {
  themeColor: "#5b4bff",
};

export default function RootLayout({ children }: LayoutProps<"/">) {
  return (
    <html lang="en" className={`${display.variable} ${body.variable}`}>
      <body>
        <Suspense fallback={null}>
          <SmoothScroll />
          <IrisTransition />
        </Suspense>
        {children}
        <CookieNotice />
      </body>
    </html>
  );
}
