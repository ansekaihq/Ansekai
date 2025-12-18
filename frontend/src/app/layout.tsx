import type { Metadata } from "next";
import { DM_Sans, Fredoka } from "next/font/google";
import { Suspense } from "react";

import { IrisTransition } from "@/components/motion/iris-transition";
import { SmoothScroll } from "@/components/motion/smooth-scroll";

import "./globals.css";

const display = Fredoka({
  variable: "--font-display",
  subsets: ["latin", "latin-ext"],
});

const body = DM_Sans({
  variable: "--font-body",
  subsets: ["latin", "latin-ext"],
});

export const metadata: Metadata = {
  title: "Anteiku",
  description: "Backend infrastructure and a web panel for multiplayer games",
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
      </body>
    </html>
  );
}
