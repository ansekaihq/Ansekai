"use client";

import { useEffect } from "react";

import { takeReturn } from "@/lib/return-to";

// A sign in with Google ends on the panel, a program that was waiting on its consent page gets its user back
export function ReturnAfterSignIn() {
  useEffect(() => {
    const back = takeReturn();

    if (back) {
      window.location.replace(back);
    }
  }, []);

  return null;
}
