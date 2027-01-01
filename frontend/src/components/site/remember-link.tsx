"use client";

import { useEffect } from "react";

import { cameFrom } from "@/lib/came-from";

// Looks at the address the site was opened with, before a click leads to a page without the label in it
export function RememberLink() {
  useEffect(() => {
    cameFrom();
  }, []);

  return null;
}
