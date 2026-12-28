"use client";

import { useEffect } from "react";

import { takeReturn } from "@/lib/return-to";

// A sign in with Google ends on the panel, a program that was waiting on its consent page gets its user back
export function ReturnAfterSignIn() {
  useEffect(() => {
    const back = takeReturn();

    // A sign in through Google that came from a game jam ends on its page, and that led here already
    const there = window.location.pathname === "/dashboard/jams" && !back?.startsWith("/connect");

    if (back && !there) {
      window.location.replace(back);
    }
  }, []);

  return null;
}
